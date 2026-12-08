#include "predictor.h"

#include "predict_engine.h"
#include <boost/algorithm/string.hpp>
#include <rime/candidate.h>
#include <rime/context.h>
#include <rime/engine.h>
#include <rime/key_event.h>
#include <rime/key_table.h>
#include <rime/menu.h>
#include <rime/schema.h>
#include <rime/translation.h>

namespace rime {

Predictor::Predictor(const Ticket& ticket, an<PredictEngine> predict_engine)
    : Processor(ticket), predict_engine_(predict_engine) {
  if (auto* config = ticket.schema ? ticket.schema->config() : nullptr) {
    config->GetInt("predictor/max_commit_interval_seconds",
                   &max_commit_interval_seconds_);
    config->GetString("predictor/trigger", &trigger_prefix_);
    if (!config->GetString("predictor/cancel_key", &cancel_key_)) {
      config->GetString("predictor/cancel_predict", &cancel_key_);
    }
  }

  auto* context = engine_->context();
  commit_connection_ = context->commit_notifier().connect(
      [this](Context* ctx) { OnCommit(ctx); });
  select_connection_ = context->select_notifier().connect(
      [this](Context* ctx) { OnSelect(ctx); });
  context_update_connection_ = context->update_notifier().connect(
      [this](Context* ctx) { OnContextUpdate(ctx); });
  delete_connection_ = context->delete_notifier().connect(
      [this](Context* ctx) { OnDelete(ctx); });

  ConnectAbortNotifier(context);
}

void Predictor::OnAbort(Context* ctx) {
  if (!predict_engine_ || !ctx || !ctx->get_option("prediction")) {
    return;
  }
  predict_engine_->Clear();
  awaiting_trigger_after_limit_ = false;
  iteration_counter_ = 0;
  if (ctx->IsComposing()) {
    self_updating_ = true;
    ctx->Clear();
    ctx->update_notifier()(ctx);
    self_updating_ = false;
  }
}

Predictor::~Predictor() {
  commit_connection_.disconnect();
  select_connection_.disconnect();
  context_update_connection_.disconnect();
  delete_connection_.disconnect();
  abort_connection_.disconnect();
}

ProcessResult Predictor::ProcessKeyEvent(const KeyEvent& key_event) {
  if (!engine_ || !predict_engine_)
    return kNoop;
  auto* ctx = engine_->context();
  auto keycode = key_event.keycode();

  // Check if this is a cancel key (BackSpace, Escape, or configured
  // cancel_key)
  bool is_cancel_key = (keycode == XK_BackSpace || keycode == XK_Escape);
  if (!is_cancel_key && !cancel_key_.empty() && keycode > 0x20 &&
      keycode < 0x7f) {
    is_cancel_key = (static_cast<char>(keycode) == cancel_key_[0]);
  }

  if (is_cancel_key) {
    last_action_ = kDelete;
    predict_engine_->Clear();
    awaiting_trigger_after_limit_ = false;
    iteration_counter_ = 0;
    if (!ctx->composition().empty() &&
        ctx->composition().back().HasTag("prediction")) {
      ctx->Clear();
      return kAccepted;
    }
  } else {
    last_action_ = kUnspecified;
  }

  if (awaiting_trigger_after_limit_ && !trigger_prefix_.empty() &&
      ctx->get_option("prediction")) {
    if (keycode > 0x20 && keycode < 0x7f) {
      string input = ctx->input();
      input += static_cast<char>(keycode);

      if (boost::ends_with(input, trigger_prefix_)) {
        awaiting_trigger_after_limit_ = false;
        Context prediction_context;
        PreparePredictionContext(ctx, &prediction_context);
        if (prediction_context.commit_history().empty()) {
          return kNoop;
        }
        auto last_commit = prediction_context.commit_history().back();
        if (last_commit.type == "punct" || last_commit.type == "raw" ||
            last_commit.type == "thru") {
          return kNoop;
        }
        bool prediction_success =
            predict_engine_->Predict(&prediction_context, last_commit.text);

        if (prediction_success) {
          ctx->PushInput(keycode);
          ctx->PopInput(trigger_prefix_.length());
          iteration_counter_ = 1;
          predict_engine_->CreatePredictSegment(ctx);
          self_updating_ = true;
          ctx->update_notifier()(ctx);
          self_updating_ = false;
          return kAccepted;
        } else {
          return kNoop;
        }
      }
    }
  }

  return kNoop;
}

void Predictor::OnSelect(Context* /*ctx*/) {
  last_action_ = kSelect;
}

void Predictor::PreparePredictionContext(Context* source,
                                         Context* target,
                                         bool respect_commit_interval) const {
  target->commit_history() = source->commit_history();
  for (const auto& option : source->options())
    target->set_option(option.first, option.second);
  target->set_property("client_app", source->get_property("client_app"));
  // History can roll over or gain unhandled raw keys between commits. Match the
  // surviving displayed suffix before applying its corresponding canonical
  // text.
  size_t overlap =
      std::min(displayed_history_.size(), target->commit_history().size());
  for (; overlap > 0; --overlap) {
    auto saved = std::prev(displayed_history_.end(), overlap);
    auto current = target->commit_history().begin();
    bool matches = true;
    for (size_t i = 0; i < overlap; ++i, ++saved, ++current) {
      if (saved->type != current->type || saved->text != current->text) {
        matches = false;
        break;
      }
    }
    if (matches) {
      break;
    }
  }
  auto canonical = std::prev(normalized_history_.end(), overlap);
  auto current = target->commit_history().begin();
  for (size_t i = 0; i < overlap; ++i, ++canonical, ++current) {
    *current = *canonical;
  }
  if (respect_commit_interval && max_commit_interval_seconds_ > 0) {
    auto& history = target->commit_history();
    const size_t active_size =
        history.size() - overlap + std::min(overlap, active_history_size_);
    history.erase(history.begin(),
                  std::next(history.begin(), history.size() - active_size));
  }
}

std::chrono::steady_clock::time_point Predictor::CommitTime() const {
  return std::chrono::steady_clock::now();
}

void Predictor::OnCommit(Context* ctx) {
  Context prediction_context;
  // Canonical snapshots retain the full history; the time boundary is applied
  // only to the private context used for learning and prediction.
  PreparePredictionContext(ctx, &prediction_context, false);
  CommitHistory displayed_commit;
  displayed_commit.Push(ctx->composition(), ctx->input());
  vector<CommitRecord> canonical_commit;
  size_t group = 0;
  bool has_group = false;
  string display_type;
  size_t end = 0;
  for (const auto& segment : ctx->composition()) {
    auto candidate = segment.GetSelectedCandidate();
    if (candidate) {
      auto genuine = Candidate::GetGenuineCandidate(candidate);
      if (has_group && display_type == candidate->type()) {
        canonical_commit[group].text += genuine->text();
      } else {
        group = canonical_commit.size();
        canonical_commit.emplace_back(
            segment.HasTag("prediction") ? "prediction" : genuine->type(),
            genuine->text());
        display_type = candidate->type();
        has_group = true;
      }
      if (segment.status >= Segment::kConfirmed) {
        has_group = false;
      }
      end = candidate->end();
    } else {
      canonical_commit.emplace_back(
          "raw",
          ctx->input().substr(segment.start, segment.end - segment.start));
      end = segment.end;
    }
  }
  if (ctx->input().size() > end) {
    canonical_commit.emplace_back("raw", ctx->input().substr(end));
  }
  if (canonical_commit.size() > CommitHistory::kMaxRecords) {
    canonical_commit.erase(canonical_commit.begin(),
                           canonical_commit.end() - CommitHistory::kMaxRecords);
  }
  auto& history = prediction_context.commit_history();
  if (displayed_commit.size() == canonical_commit.size() &&
      displayed_commit.size() <= history.size()) {
    auto actual =
        std::prev(ctx->commit_history().end(), displayed_commit.size());
    const bool matches =
        std::equal(displayed_commit.begin(), displayed_commit.end(), actual,
                   [](const CommitRecord& lhs, const CommitRecord& rhs) {
                     return lhs.type == rhs.type && lhs.text == rhs.text;
                   });
    if (matches) {
      auto target = std::prev(history.end(), canonical_commit.size());
      std::copy(canonical_commit.begin(), canonical_commit.end(), target);
    }
  }
  displayed_history_ = ctx->commit_history();
  normalized_history_ = std::move(history);
  if (!displayed_commit.empty()) {
    const auto now = CommitTime();
    if (max_commit_interval_seconds_ > 0 && last_commit_time_ &&
        now - *last_commit_time_ >
            std::chrono::seconds(max_commit_interval_seconds_)) {
      active_history_size_ = displayed_commit.size();
    } else {
      active_history_size_ += displayed_commit.size();
    }
    active_history_size_ =
        std::min(active_history_size_, displayed_history_.size());
    last_commit_time_ = now;
  }
}

void Predictor::OnDelete(Context* ctx) {
  if (!predict_engine_ || !ctx || !ctx->get_option("prediction") ||
      ctx->composition().empty() ||
      !ctx->composition().back().HasTag("prediction")) {
    return;
  }
  awaiting_trigger_after_limit_ = false;
  Context prediction_context;
  PreparePredictionContext(ctx, &prediction_context);
  if (prediction_context.commit_history().empty()) {
    predict_engine_->Clear();
    iteration_counter_ = 0;
    return;
  }
  auto last_commit = prediction_context.commit_history().back();
  auto selected_candidate = ctx->GetSelectedCandidate();
  if (!selected_candidate) {
    return;
  }
  auto genuine = Candidate::GetGenuineCandidate(selected_candidate);
  predict_engine_->UpdatePredict(&prediction_context, last_commit.text,
                                 genuine->text(), true);
  self_updating_ = true;
  ctx->Clear();
  self_updating_ = false;
  PredictAndUpdate(ctx, last_commit.text);
}

void Predictor::OnContextUpdate(Context* ctx) {
  if (self_updating_ || !predict_engine_ || !ctx ||
      !ctx->composition().empty() || !ctx->get_option("prediction") ||
      last_action_ == kDelete) {
    return;
  }

  Context prediction_context;
  PreparePredictionContext(ctx, &prediction_context);
  const auto& history = prediction_context.commit_history();
  if (history.empty()) {
    awaiting_trigger_after_limit_ = false;
    PredictAndUpdate(ctx, "$");
    iteration_counter_ = 1;
    return;
  }

  auto last_commit = history.back();
  if (last_commit.type == "punct" || last_commit.type == "raw" ||
      last_commit.type == "thru") {
    predict_engine_->Clear();
    awaiting_trigger_after_limit_ = false;
    iteration_counter_ = 0;
    last_action_ = kUnspecified;
    return;
  }
  if (history.size() >= 2) {
    auto pre_last_commit = *std::prev(history.end(), 2);
    predict_engine_->UpdatePredict(&prediction_context, pre_last_commit.text,
                                   last_commit.text, false);
  }
  if (last_commit.type == "prediction") {
    int max_iterations = predict_engine_->max_iterations();
    last_action_ = kUnspecified;
    if (max_iterations > 0 && iteration_counter_ >= max_iterations) {
      predict_engine_->Clear();
      awaiting_trigger_after_limit_ = !trigger_prefix_.empty();
      iteration_counter_ = 0;
      auto* engine_ctx = engine_->context();
      if (engine_ctx && !engine_ctx->composition().empty() &&
          engine_ctx->composition().back().HasTag("prediction")) {
        engine_ctx->Clear();
      }
      return;
    }
    awaiting_trigger_after_limit_ = false;
    iteration_counter_++;
    PredictAndUpdate(ctx, last_commit.text);
    return;
  }

  awaiting_trigger_after_limit_ = false;
  iteration_counter_ = 1;
  PredictAndUpdate(ctx, last_commit.text);
}

void Predictor::PredictAndUpdate(Context* ctx, const string& context_query) {
  if (!ctx || !predict_engine_)
    return;
  Context prediction_context;
  PreparePredictionContext(ctx, &prediction_context);
  if (predict_engine_->Predict(&prediction_context, context_query)) {
    predict_engine_->CreatePredictSegment(ctx);
    self_updating_ = true;
    ctx->update_notifier()(ctx);
    self_updating_ = false;
  }
}

PredictorComponent::PredictorComponent(
    an<PredictEngineComponent> engine_factory)
    : engine_factory_(engine_factory) {}

PredictorComponent::~PredictorComponent() = default;

Predictor* PredictorComponent::Create(const Ticket& ticket) {
  return new Predictor(ticket, engine_factory_->GetInstance(ticket));
}

}  // namespace rime
