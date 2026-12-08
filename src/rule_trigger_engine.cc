#include "rule_trigger_engine.h"

#include "predict_defaults.h"

#include <sqlite3.h>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <rime/config.h>
#include <rime/resource.h>
#include <rime/service.h>

namespace rime {

int ParseMonthDay(const string& month_day);

namespace {

bool IsCalendarDate(const string& date, bool require_year) {
  if (!require_year && date.size() == 5)
    return date[2] == '-' && ParseMonthDay(date) > 0;
  if (date.size() != 10 || date[4] != '-' || date[7] != '-' ||
      !std::all_of(date.begin(), date.begin() + 4,
                   [](unsigned char ch) { return std::isdigit(ch); }) ||
      ParseMonthDay(date.substr(5)) < 0)
    return false;
  const int year = std::stoi(date.substr(0, 4));
  if (year < 1)
    return false;
  return date.substr(5) != "02-29" ||
         (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
}

string ColumnText(sqlite3_stmt* stmt, int index) {
  const unsigned char* text = sqlite3_column_text(stmt, index);
  return text ? reinterpret_cast<const char*>(text) : string();
}

int ReadVersion(sqlite3* db, const char* key) {
  sqlite3_stmt* stmt = nullptr;
  std::string sql =
      std::string("SELECT value FROM meta WHERE key='") + key + "'";
  int version = 0;
  if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      const string text = ColumnText(stmt, 0);
      const auto result =
          std::from_chars(text.data(), text.data() + text.size(), version);
      if (result.ec != std::errc() || result.ptr != text.data() + text.size()) {
        version = 0;
      }
    }
  }
  sqlite3_finalize(stmt);
  return version;
}

int ReadInt(const an<ConfigMap>& map, const string& key, int default_value) {
  if (!map)
    return default_value;
  auto item = map->GetValue(key);
  if (!item)
    return default_value;
  int value = default_value;
  return item->GetInt(&value) ? value : default_value;
}

string ReadString(const an<ConfigMap>& map, const string& key) {
  if (!map)
    return string();
  auto item = map->GetValue(key);
  return item ? item->str() : string();
}

string ReadString(const an<ConfigMap>& map,
                  const string& key,
                  const string& default_value) {
  if (!map)
    return default_value;
  auto item = map->GetValue(key);
  return item ? item->str() : default_value;
}

vector<string> ReadCandidateList(const an<ConfigMap>& map) {
  vector<string> candidates;
  if (!map)
    return candidates;
  if (auto value = map->GetValue("candidate")) {
    if (!value->str().empty()) {
      candidates.push_back(value->str());
    }
  }
  auto list = As<ConfigList>(map->Get("candidates"));
  if (!list)
    return candidates;
  for (size_t i = 0; i < list->size(); ++i) {
    auto value = list->GetValueAt(i);
    if (value && !value->str().empty()) {
      candidates.push_back(value->str());
    }
  }
  return candidates;
}

}  // namespace

RuleTriggerEngine::RuleTriggerEngine() {
  LoadBuiltinCalendarDefaults();
  RegisterTemplates();
}

bool RuleTriggerEngine::LoadCalendar(const path& calendar_path) {
  Config config;
  if (!config.LoadFromFile(calendar_path)) {
    return false;
  }

  if (auto solar_terms = config.GetMap("solar_terms")) {
    for (auto it = solar_terms->begin(); it != solar_terms->end(); ++it) {
      if (!IsCalendarDate(it->first, false)) {
        LOG(WARNING) << "invalid solar-term date: " << it->first;
        continue;
      }
      if (auto value = As<ConfigValue>(it->second)) {
        solar_terms_[it->first] = value->str();
      }
    }
  }

  if (auto holidays = config.GetMap("holidays")) {
    for (auto it = holidays->begin(); it != holidays->end(); ++it) {
      if (!IsCalendarDate(it->first, true)) {
        LOG(WARNING) << "invalid holiday date: " << it->first;
        continue;
      }
      vector<string> tags;
      auto list = As<ConfigList>(it->second);
      if (!list)
        continue;
      for (size_t i = 0; i < list->size(); ++i) {
        if (auto value = list->GetValueAt(i)) {
          tags.push_back(value->str());
        }
      }
      holidays_[it->first] = std::move(tags);
    }
  }
  if (auto recurring = config.GetMap("recurring_holidays")) {
    for (const auto& item : *recurring) {
      if (item.first.size() != 5 || !IsCalendarDate(item.first, false)) {
        LOG(WARNING) << "invalid recurring holiday date: " << item.first;
        continue;
      }
      if (auto list = As<ConfigList>(item.second)) {
        vector<string> tags;
        for (size_t i = 0; i < list->size(); ++i) {
          auto value = list->GetValueAt(i);
          if (value && !value->str().empty())
            tags.push_back(value->str());
        }
        recurring_holidays_[item.first] = std::move(tags);
      }
    }
  }
  return true;
}

bool RuleTriggerEngine::LoadFromDB(const path& db_path) {
  sqlite3* db = nullptr;
  if (sqlite3_open(db_path.string().c_str(), &db) != SQLITE_OK) {
    if (db) {
      sqlite3_close(db);
    }
    return false;
  }
  InitSchema(db);
  SeedBuiltinRules(db);
  SeedBuiltinHolidays(db);
  ReloadRules(db);
  LoadHolidaysFromDB(db);
  sqlite3_close(db);
  return true;
}

void RuleTriggerEngine::LoadRuleList(const an<ConfigList>& rule_list,
                                     const path& rules_root) {
  if (!rule_list)
    return;

  for (size_t i = 0; i < rule_list->size(); ++i) {
    // 检查是否为外部文件引用（字符串条目，如 "my_rules.yaml"）
    if (auto value = rule_list->GetValueAt(i)) {
      const string& file_name = value->str();
      if (!file_name.empty()) {
        path file_path = rules_root / file_name;
        Config file_config;
        if (!file_config.LoadFromFile(file_path)) {
          LOG(WARNING) << "predict: failed to load trigger rules file: "
                       << file_path;
          continue;
        }
        // 外部规则文件支持两种格式：
        // 1. patch: rules/+: 列表（推荐）
        // 2. 顶层 predict_trigger_rules 列表（旧格式，向后兼容）
        an<ConfigList> nested_list;
        if (auto patch_map = file_config.GetMap("patch")) {
          // key 字面含斜杠，直接用 ConfigMap::Get 不做路径分割
          nested_list = As<ConfigList>(patch_map->Get("rules/+"));
        }
        if (!nested_list) {
          nested_list = file_config.GetList("predict_trigger_rules");
        }
        if (nested_list) {
          LoadRuleList(nested_list, file_path.parent_path());
        }
      }
      continue;
    }

    auto rule_map = As<ConfigMap>(rule_list->GetAt(i));
    if (!rule_map)
      continue;

    // 检查是否为模板规则
    if (rule_map->Get("template")) {
      auto expanded = ExpandTemplate(rule_map);
      rules_.insert(rules_.end(), expanded.begin(), expanded.end());
      continue;
    }

    // 普通规则处理（原有逻辑）
    string trigger = ReadString(rule_map, "trigger");
    if (trigger.empty())
      continue;
    vector<string> candidates = ReadCandidateList(rule_map);
    if (candidates.empty())
      continue;

    int hour_min = ReadInt(rule_map, "hour_min", -1);
    int hour_max = ReadInt(rule_map, "hour_max", -1);
    int weekday = ReadInt(rule_map, "weekday", -1);
    int priority = ReadInt(rule_map, "priority", 100);
    string tag = ReadString(rule_map, "tag");

    string match_type_str = ReadString(rule_map, "match_type");
    MatchType match_type = MatchType::Exact;
    if (match_type_str == "prefix") {
      match_type = MatchType::Prefix;
    } else if (match_type_str == "suffix") {
      match_type = MatchType::Suffix;
    } else if (match_type_str == "contains") {
      match_type = MatchType::Contains;
    }

    vector<string> scenes;
    auto scenes_list = As<ConfigList>(rule_map->Get("scenes"));
    if (scenes_list) {
      for (size_t j = 0; j < scenes_list->size(); ++j) {
        auto value = scenes_list->GetValueAt(j);
        if (value && !value->str().empty()) {
          scenes.push_back(value->str());
        }
      }
    }

    string month_day_start = ReadString(rule_map, "month_day_start");
    string month_day_end = ReadString(rule_map, "month_day_end");

    for (const auto& candidate : candidates) {
      TriggerRule rule;
      rule.trigger = trigger;
      rule.hour_min = hour_min;
      rule.hour_max = hour_max;
      rule.weekday = weekday;
      rule.tag = tag;
      rule.candidate = candidate;
      rule.priority = priority--;
      rule.is_user = true;
      rule.match_type = match_type;
      rule.scenes = scenes;
      rule.month_day_start = month_day_start;
      rule.month_day_end = month_day_end;
      rules_.push_back(std::move(rule));
    }
  }
}

void RuleTriggerEngine::LoadFromConfig(Config* config) {
  if (!config)
    return;

  if (!config->GetBool(
          "predictor/predict_trigger_rules/enable_calendar_prediction",
          &calendar_prediction_enabled_))
    config->GetBool("predict_trigger_rules/enable_calendar_prediction",
                    &calendar_prediction_enabled_);

  bool enable_builtin_rules = true;
  if (!config->GetBool("predictor/predict_trigger_rules/enable_builtin_rules",
                       &enable_builtin_rules))
    config->GetBool("predict_trigger_rules/enable_builtin_rules",
                    &enable_builtin_rules);
  if (!enable_builtin_rules) {
    rules_.erase(
        std::remove_if(rules_.begin(), rules_.end(),
                       [](const TriggerRule& rule) { return !rule.is_user; }),
        rules_.end());
  }
  bool inherit_calendar = true;
  if (!config->GetBool("predictor/predict_trigger_rules/inherit_calendar",
                       &inherit_calendar))
    config->GetBool("predict_trigger_rules/inherit_calendar",
                    &inherit_calendar);
  if (!inherit_calendar) {
    solar_terms_.clear();
    holidays_.clear();
    recurring_holidays_.clear();
  }

  path rules_root;
  the<ResourceResolver> resolver(
      Service::instance().CreateResourceResolver({"userdb", "", ""}));
  rules_root = resolver->ResolvePath("");

  // Try production path first: predictor/predict_trigger_rules (ConfigMap)
  auto trigger_map = config->GetMap("predictor/predict_trigger_rules");
  if (!trigger_map) {
    // Fallback 1: top-level predict_trigger_rules as ConfigMap
    trigger_map = config->GetMap("predict_trigger_rules");
  }

  if (trigger_map) {
    // calendar_data: 日历数据文件（节气/节假日）
    if (auto cal_value = As<ConfigValue>(trigger_map->Get("calendar_data"))) {
      const string& cal_file = cal_value->str();
      if (!cal_file.empty()) {
        LoadCalendar(rules_root / cal_file);
      }
    }

    // rules: 规则列表（字符串文件引用 或 内联规则 map）
    auto rule_list = As<ConfigList>(trigger_map->Get("rules"));
    if (rule_list) {
      LoadRuleList(rule_list, rules_root);
    }
  } else {
    // Fallback 2: top-level predict_trigger_rules as ConfigList directly
    // (used in unit tests that set rules inline without a wrapping map)
    auto rule_list = config->GetList("predict_trigger_rules");
    if (rule_list) {
      LoadRuleList(rule_list, rules_root);
    }
  }

  std::stable_sort(rules_.begin(), rules_.end(),
                   [](const TriggerRule& lhs, const TriggerRule& rhs) {
                     if (lhs.is_user != rhs.is_user)
                       return lhs.is_user > rhs.is_user;
                     return lhs.priority > rhs.priority;
                   });
}

std::tm RuleTriggerEngine::LocalTime() const {
  const std::time_t now = std::time(nullptr);
  return *std::localtime(&now);
}

vector<string> RuleTriggerEngine::MatchCalendar(const string& query) const {
  if (!calendar_prediction_enabled_ || query != builtin_calendar_trigger())
    return {};

  const auto now = LocalTime();
  const auto& weekdays = builtin_weekdays();
  if (now.tm_wday < 0 || now.tm_wday >= static_cast<int>(weekdays.size()))
    return {};
  vector<string> candidates{weekdays[now.tm_wday]};
  const auto calendar = GetCalendarInfo(now);
  const auto append = [&](const string& name) {
    if (!name.empty() && std::find(candidates.begin(), candidates.end(),
                                   name) == candidates.end())
      candidates.push_back(name);
  };
  append(calendar.solar_term);
  for (const auto& name : calendar.holidays)
    append(name);
  return candidates;
}

vector<string> RuleTriggerEngine::Match(const string& query,
                                        const string& scene,
                                        bool user_only) const {
  if (query.empty() || rules_.empty()) {
    return {};
  }

  const std::tm now = LocalTime();
  set<string> tags = GetTodayTags(scene, now);
  vector<string> results;
  set<string> seen;

  // First pass: collect all matching candidates
  vector<string> all_candidates;
  for (const auto& rule : rules_) {
    if (user_only && !rule.is_user)
      continue;
    if (!MatchRule(rule, query, scene, tags, now))
      continue;
    if (seen.insert(rule.candidate).second) {
      all_candidates.push_back(rule.candidate);
    }
  }

  // Second pass: if any candidate equals the query, return only those
  for (const auto& candidate : all_candidates) {
    if (candidate == query) {
      results.push_back(candidate);
    }
  }

  // If no exact match, return all candidates
  if (results.empty()) {
    results = std::move(all_candidates);
  }

  return results;
}

void RuleTriggerEngine::LoadBuiltinCalendarDefaults() {
  solar_terms_ = builtin_solar_terms();
  holidays_.clear();
  recurring_holidays_ = builtin_recurring_holidays();
}

void RuleTriggerEngine::InitSchema(sqlite3* db) {
  static const char* kSql =
      "CREATE TABLE IF NOT EXISTS trigger_rules ("
      "id INTEGER PRIMARY KEY AUTOINCREMENT,"
      "trigger TEXT NOT NULL,"
      "hour_min INTEGER NOT NULL DEFAULT -1,"
      "hour_max INTEGER NOT NULL DEFAULT -1,"
      "weekday INTEGER NOT NULL DEFAULT -1,"
      "tag TEXT NOT NULL DEFAULT '',"
      "candidate TEXT NOT NULL,"
      "priority INTEGER NOT NULL DEFAULT 0,"
      "is_user INTEGER NOT NULL DEFAULT 0);"
      "CREATE UNIQUE INDEX IF NOT EXISTS idx_trigger_rules_uniq "
      "ON trigger_rules(trigger, hour_min, hour_max, weekday, tag, candidate);"
      "CREATE TABLE IF NOT EXISTS holidays ("
      "id INTEGER PRIMARY KEY AUTOINCREMENT,"
      "date TEXT NOT NULL,"
      "tag TEXT NOT NULL,"
      "UNIQUE(date, tag));"
      "CREATE TABLE IF NOT EXISTS meta ("
      "key TEXT PRIMARY KEY,"
      "value TEXT NOT NULL);"
      "INSERT OR IGNORE INTO meta(key, value) VALUES('version', '0');"
      "INSERT OR IGNORE INTO meta(key, value) VALUES('holidays_version', '0');";
  sqlite3_exec(db, kSql, nullptr, nullptr, nullptr);
}

void RuleTriggerEngine::SeedBuiltinRules(sqlite3* db) {
  const int current_version = ReadVersion(db, "version");
  if (current_version >= kTriggerRulesVersion) {
    return;
  }
  sqlite3_exec(db, "BEGIN", nullptr, nullptr, nullptr);

  if (current_version < 3) {
    sqlite3_exec(db,
                 "DELETE FROM trigger_rules "
                 "WHERE trigger='这个接口' "
                 "AND hour_min=-1 "
                 "AND hour_max=-1 "
                 "AND weekday=-1 "
                 "AND tag='scene_programming' "
                 "AND candidate='返回数据' "
                 "AND is_user=0",
                 nullptr, nullptr, nullptr);
  }
  if (current_version < 4) {
    // Replace only the old broad-tag builtins; retain all user-owned rules.
    sqlite3_exec(
        db,
        "DELETE FROM trigger_rules WHERE is_user=0 AND trigger='今天是' "
        "AND hour_min=-1 AND hour_max=-1 AND weekday=-1 AND "
        "((tag='chinese_solar' AND candidate IN ('清明节','冬至')) "
        "OR (tag='holiday' AND candidate='五一'))",
        nullptr, nullptr, nullptr);
  }

  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(
          db,
          "INSERT OR IGNORE INTO trigger_rules "
          "(trigger, hour_min, hour_max, weekday, tag, candidate, priority, "
          "is_user) VALUES (?, ?, ?, ?, ?, ?, ?, 0)",
          -1, &stmt, nullptr) == SQLITE_OK) {
    for (const auto& rule : builtin_rules()) {
      sqlite3_bind_text(stmt, 1, rule.trigger.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_int(stmt, 2, rule.hour_min);
      sqlite3_bind_int(stmt, 3, rule.hour_max);
      sqlite3_bind_int(stmt, 4, rule.weekday);
      sqlite3_bind_text(stmt, 5, rule.tag.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(stmt, 6, rule.candidate.c_str(), -1, SQLITE_TRANSIENT);
      sqlite3_bind_int(stmt, 7, rule.priority);
      sqlite3_step(stmt);
      sqlite3_reset(stmt);
      sqlite3_clear_bindings(stmt);
    }
  }
  sqlite3_finalize(stmt);

  stmt = nullptr;
  if (sqlite3_prepare_v2(db, "UPDATE meta SET value=? WHERE key='version'", -1,
                         &stmt, nullptr) == SQLITE_OK) {
    string version = std::to_string(kTriggerRulesVersion);
    sqlite3_bind_text(stmt, 1, version.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(stmt);
  }
  sqlite3_finalize(stmt);
  sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
}

void RuleTriggerEngine::SeedBuiltinHolidays(sqlite3* db) {
  if (ReadVersion(db, "holidays_version") >= kHolidaysVersion) {
    return;
  }
  sqlite3_exec(db, "BEGIN", nullptr, nullptr, nullptr);

  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(
          db, "INSERT OR IGNORE INTO holidays (date, tag) VALUES (?, ?)", -1,
          &stmt, nullptr) == SQLITE_OK) {
    for (const auto& holiday : builtin_holidays()) {
      for (const auto& tag : holiday.second) {
        sqlite3_bind_text(stmt, 1, holiday.first.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, tag.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
      }
    }
  }
  sqlite3_finalize(stmt);

  stmt = nullptr;
  if (sqlite3_prepare_v2(db,
                         "UPDATE meta SET value=? WHERE key='holidays_version'",
                         -1, &stmt, nullptr) == SQLITE_OK) {
    string version = std::to_string(kHolidaysVersion);
    sqlite3_bind_text(stmt, 1, version.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(stmt);
  }
  sqlite3_finalize(stmt);
  sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
}

void RuleTriggerEngine::LoadHolidaysFromDB(sqlite3* db) {
  holidays_.clear();
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, "SELECT date, tag FROM holidays ORDER BY date", -1,
                         &stmt, nullptr) != SQLITE_OK) {
    return;
  }

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    string date = ColumnText(stmt, 0);
    string tag = ColumnText(stmt, 1);
    holidays_[date].push_back(tag);
  }
  sqlite3_finalize(stmt);
}

void RuleTriggerEngine::ReloadRules(sqlite3* db) {
  rules_.clear();
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(
          db,
          "SELECT trigger, hour_min, hour_max, weekday, tag, candidate, "
          "priority, is_user "
          "FROM trigger_rules ORDER BY is_user DESC, priority DESC",
          -1, &stmt, nullptr) != SQLITE_OK) {
    return;
  }

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    TriggerRule rule;
    rule.trigger = ColumnText(stmt, 0);
    rule.hour_min = sqlite3_column_int(stmt, 1);
    rule.hour_max = sqlite3_column_int(stmt, 2);
    rule.weekday = sqlite3_column_int(stmt, 3);
    rule.tag = ColumnText(stmt, 4);
    rule.candidate = ColumnText(stmt, 5);
    rule.priority = sqlite3_column_int(stmt, 6);
    rule.is_user = sqlite3_column_int(stmt, 7) != 0;
    rules_.push_back(std::move(rule));
  }
  sqlite3_finalize(stmt);
}

RuleTriggerEngine::CalendarInfo RuleTriggerEngine::GetCalendarInfo(
    const std::tm& now) const {
  CalendarInfo calendar;
  char month_day[6] = {0};
  std::snprintf(month_day, sizeof(month_day), "%02d-%02d", now.tm_mon + 1,
                now.tm_mday);
  char year_month_day[11] = {0};
  std::snprintf(year_month_day, sizeof(year_month_day), "%04d-%02d-%02d",
                now.tm_year + 1900, now.tm_mon + 1, now.tm_mday);
  auto solar_term = solar_terms_.find(year_month_day);
  if (solar_term == solar_terms_.end())
    solar_term = solar_terms_.find(month_day);
  if (solar_term != solar_terms_.end() && !solar_term->second.empty()) {
    calendar.solar_term = solar_term->second;
  }
  auto recurring = recurring_holidays_.find(month_day);
  if (recurring != recurring_holidays_.end() && !recurring->second.empty()) {
    calendar.holidays = recurring->second;
  }
  auto holiday = holidays_.find(year_month_day);
  if (holiday != holidays_.end()) {
    calendar.holidays.insert(calendar.holidays.end(), holiday->second.begin(),
                             holiday->second.end());
  }
  return calendar;
}

set<string> RuleTriggerEngine::GetTodayTags(const string& scene,
                                            const std::tm& now) const {
  set<string> tags;
  tags.insert("weekday_" + std::to_string(now.tm_wday));
  tags.insert("scene_" + (scene.empty() ? string("general") : scene));
  const auto calendar = GetCalendarInfo(now);
  if (!calendar.solar_term.empty()) {
    tags.insert(calendar.solar_term);
    tags.insert("chinese_solar");
  }
  if (!calendar.holidays.empty()) {
    tags.insert(calendar.holidays.begin(), calendar.holidays.end());
    tags.insert("holiday");
  }
  return tags;
}

// 解析 "MM-DD" 格式日期字符串，返回 MMDD 整数，如 "01-15" -> 115
// 返回 -1 表示解析失败
int ParseMonthDay(const string& month_day) {
  if (month_day.size() != 5 || (month_day[2] != '-' && month_day[2] != '/') ||
      !std::isdigit(static_cast<unsigned char>(month_day[0])) ||
      !std::isdigit(static_cast<unsigned char>(month_day[1])) ||
      !std::isdigit(static_cast<unsigned char>(month_day[3])) ||
      !std::isdigit(static_cast<unsigned char>(month_day[4]))) {
    return -1;
  }
  const int month = std::stoi(month_day.substr(0, 2));
  const int day = std::stoi(month_day.substr(3, 2));
  static const int days[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12 || day < 1 || day > days[month - 1])
    return -1;
  return month * 100 + day;
}

bool RuleTriggerEngine::MatchRule(const TriggerRule& rule,
                                  const string& query,
                                  const string& scene,
                                  const set<string>& tags,
                                  const std::tm& now) const {
  // 1. trigger + match_type 检查 (最基础的字符串匹配)
  bool match_trigger = false;
  switch (rule.match_type) {
    case MatchType::Exact:
      match_trigger = (rule.trigger == query);
      break;
    case MatchType::Prefix:
      match_trigger =
          (query.size() >= rule.trigger.size() &&
           query.compare(0, rule.trigger.size(), rule.trigger) == 0);
      break;
    case MatchType::Suffix:
      match_trigger = (query.size() >= rule.trigger.size() &&
                       query.compare(query.size() - rule.trigger.size(),
                                     rule.trigger.size(), rule.trigger) == 0);
      break;
    case MatchType::Contains:
      match_trigger = (query.find(rule.trigger) != string::npos);
      break;
  }
  if (!match_trigger) {
    return false;
  }

  // 2. weekday 检查
  if (rule.weekday >= 0 && rule.weekday != now.tm_wday) {
    return false;
  }

  // 3. hour range 检查
  if (rule.hour_min >= 0 && now.tm_hour < rule.hour_min) {
    return false;
  }
  if (rule.hour_max >= 0 && now.tm_hour >= rule.hour_max) {
    return false;
  }

  // 4. month-day range 检查 (支持跨年范围)
  if (!rule.month_day_start.empty() || !rule.month_day_end.empty()) {
    int current_md = (now.tm_mon + 1) * 100 + now.tm_mday;
    int start_md = ParseMonthDay(rule.month_day_start);
    int end_md = ParseMonthDay(rule.month_day_end);
    if (start_md < 0 || end_md < 0)
      return false;
    {
      bool in_range;
      if (start_md <= end_md) {
        // 正常范围，如 01-01 到 12-31
        in_range = (current_md >= start_md && current_md <= end_md);
      } else {
        // 跨年范围，如 12-01 到 02-05
        in_range = (current_md >= start_md || current_md <= end_md);
      }
      if (!in_range) {
        return false;
      }
    }
  }

  // 5. scene allowlist 检查 (scene 是一级概念，直接判断)
  if (!rule.scenes.empty()) {
    bool scene_matched = false;
    for (const auto& allowed : rule.scenes) {
      if (scene == allowed) {
        scene_matched = true;
        break;
      }
    }
    if (!scene_matched) {
      return false;
    }
  }

  // 6. tag 检查
  if (!rule.tag.empty() && tags.find(rule.tag) == tags.end()) {
    return false;
  }

  return true;
}

// ========== 模板系统实现 ==========

void RuleTriggerEngine::RegisterTemplates() {
  template_registry_["time_greeting"] = ExpandTimeGreeting;
  template_registry_["holiday_greeting"] = ExpandHolidayGreeting;
  template_registry_["weekday_reminder"] = ExpandWeekdayReminder;
}

vector<TriggerRule> RuleTriggerEngine::ExpandTemplate(
    const an<ConfigMap>& template_config) const {
  string template_name = ReadString(template_config, "template");
  if (template_name.empty()) {
    LOG(WARNING) << "Template config missing 'template' field, skipping";
    return {};
  }

  auto it = template_registry_.find(template_name);
  if (it == template_registry_.end()) {
    LOG(WARNING) << "Unknown template: " << template_name << ", skipping";
    return {};
  }

  int base_priority = ReadInt(template_config, "base_priority", 100);
  return it->second(template_config, base_priority);
}

vector<TriggerRule> RuleTriggerEngine::ExpandTimeGreeting(
    const an<ConfigMap>& config,
    int base_priority) {
  vector<TriggerRule> rules;
  auto items = As<ConfigList>(config->Get("items"));
  if (!items) {
    LOG(WARNING) << "time_greeting template missing 'items' field, skipping";
    return rules;
  }

  int current_priority = base_priority;
  for (size_t i = 0; i < items->size(); ++i) {
    auto item = As<ConfigMap>(items->GetAt(i));
    if (!item)
      continue;

    string trigger = ReadString(item, "trigger");
    int hour_min = ReadInt(item, "hour_min", -1);
    int hour_max = ReadInt(item, "hour_max", -1);
    vector<string> candidates = ReadCandidateList(item);

    if (trigger.empty() || candidates.empty()) {
      LOG(WARNING) << "time_greeting item missing trigger or candidates, "
                      "skipping";
      continue;
    }

    // 验证时间范围
    if (hour_min >= 0 && hour_max >= 0 && hour_min >= hour_max) {
      LOG(WARNING) << "time_greeting item has invalid hour range (" << hour_min
                   << " >= " << hour_max << "), skipping";
      continue;
    }

    for (const auto& candidate : candidates) {
      TriggerRule rule;
      rule.trigger = trigger;
      rule.hour_min = hour_min;
      rule.hour_max = hour_max;
      rule.candidate = candidate;
      rule.priority = current_priority--;
      rule.is_user = true;
      rules.push_back(std::move(rule));
    }
  }

  return rules;
}

vector<TriggerRule> RuleTriggerEngine::ExpandHolidayGreeting(
    const an<ConfigMap>& config,
    int base_priority) {
  vector<TriggerRule> rules;
  auto holidays = As<ConfigList>(config->Get("holidays"));
  if (!holidays) {
    LOG(WARNING)
        << "holiday_greeting template missing 'holidays' field, skipping";
    return rules;
  }

  string candidate_template =
      ReadString(config, "candidate_template", "{holiday}快乐");
  string trigger_field = ReadString(config, "trigger", "");
  const bool calendar_only =
      ReadString(config, "calendar_only", "true") != "false";

  int current_priority = base_priority;
  for (size_t i = 0; i < holidays->size(); ++i) {
    auto value = holidays->GetValueAt(i);
    if (!value || value->str().empty())
      continue;

    string holiday = value->str();
    string trigger = trigger_field.empty() ? holiday : trigger_field;
    string candidate = candidate_template;

    // 简单的模板替换：{holiday} -> 实际节日名
    size_t pos = candidate.find("{holiday}");
    if (pos != string::npos) {
      candidate.replace(pos, 9, holiday);
    }

    TriggerRule rule;
    rule.trigger = trigger;
    rule.candidate = candidate;
    if (calendar_only)
      rule.tag = holiday;
    rule.priority = current_priority--;
    rule.is_user = true;
    rules.push_back(std::move(rule));
  }

  return rules;
}

vector<TriggerRule> RuleTriggerEngine::ExpandWeekdayReminder(
    const an<ConfigMap>& config,
    int base_priority) {
  vector<TriggerRule> rules;
  auto items = As<ConfigList>(config->Get("items"));
  if (!items) {
    LOG(WARNING) << "weekday_reminder template missing 'items' field, skipping";
    return rules;
  }

  int current_priority = base_priority;
  for (size_t i = 0; i < items->size(); ++i) {
    auto item = As<ConfigMap>(items->GetAt(i));
    if (!item)
      continue;

    string trigger = ReadString(item, "trigger");
    int weekday = ReadInt(item, "weekday", -1);
    vector<string> candidates = ReadCandidateList(item);

    if (trigger.empty() || candidates.empty()) {
      LOG(WARNING) << "weekday_reminder item missing required fields, "
                      "skipping";
      continue;
    }

    // 验证 weekday 范围（-1 表示不限制，0-6 表示周日到周六）
    if (weekday < -1 || weekday > 6) {
      LOG(WARNING) << "weekday_reminder item has invalid weekday (" << weekday
                   << "), skipping";
      continue;
    }

    for (const auto& candidate : candidates) {
      TriggerRule rule;
      rule.trigger = trigger;
      rule.weekday = weekday;
      rule.candidate = candidate;
      rule.priority = current_priority--;
      rule.is_user = true;
      rules.push_back(std::move(rule));
    }
  }

  return rules;
}

}  // namespace rime
