# librime-predict-leveldb

[中文说明](README.md) | English

A librime plugin that predicts the next word from commit history.

This is a modified version of `rime/librime-predict`. It uses `predict.userdb` as a learnable user database and supports `predict.db` as a read-only fallback prediction database.

## Usage

1. In `*.schema.yaml`, add `predictor` to `engine/processors` before `key_binder`, and add `predict_translator` to `engine/translators`.

You can also patch the schema directly:

```yaml
patch:
  'engine/processors/@before 0': predictor
  'engine/translators/@before 0': predict_translator
```

2. Add the `prediction` switch:

```yaml
switches:
  - name: prediction
    states: [ Disable Prediction, Enable Prediction ]
    reset: 1
```

3. Configure the predictor (this example enables learning):

```yaml
predictor:
  # User prediction database in the user data directory.
   # A .userdb name enables learning; omitting db defaults to static predict.db.
  db: predict.userdb
  # Static fallback prediction database in the user/shared data directory.
  # Default: 'predict.db'
  # Query order: db first, fallback_db second.
  fallback_db: predict.db
  # Maximum number of prediction candidates shown each time.
  # Default: 0, which means show all candidates.
  max_candidates: 5
  # Maximum number of continuous prediction steps.
  # Default: 0, which means unlimited.
  max_iterations: 1
  # When user-db candidates are fewer than this value,
  # continue filling from fallback_db.
  # Default: 3
  min_candidates: 3
  # 1 queries single commits; 2 also joins the last two commits for lookup.
  max_context_commits: 2
  # Maximum interval between adjacent commits, in seconds. Default: 10.
  # Exactly the threshold is allowed; 0 or negative disables the time limit.
  max_commit_interval_seconds: 10
  # Shared promotion window before auto-priority rules; 0 disables promotion.
  # Older learned candidates remain eligible. Default: 7200 seconds.
  recent_learning_seconds: 7200
  # Priority of custom rule candidates: high, auto (default), or low.
  user_rule_priority: auto
  # Retention period in days for deleted records when exporting
  # to predict.userdb.txt. Default: 0, which means never prune.
  garbage_expire_days: 90
  # Key sequence used to continue prediction after max_iterations is reached.
  trigger: 'jj'
  # Extra key used to close the prediction menu.
  cancel_key: "'"
```

Notes:

- The database configuration selects the implementation automatically: `db: predict.userdb` (or another `.userdb` name) enables learning; `db: predict.db` (or another name without that suffix) selects upstream-style static prediction. Omitting `db` defaults to static `predict.db`, resolved from the user directory and then the shared directory.
- Static mode queries only the latest commit and retains `max_candidates`, `max_iterations`, and the `prediction` switch. It creates neither a prediction LevelDB nor a SQLite rule database, and does not learn, join two commits, or run scene/calendar rules. Learning, rule, and scene settings below apply to learning mode.
- An explicit nonempty `predictor/predictdb` still selects a user database, preserving existing `predictdb: predict.userdb` plus `db: predict.db` configurations. New configurations should use `db: predict.userdb` plus `fallback_db: predict.db`.
- In learning mode, `db` records user commits and deletions.
- `fallback_db` is a read-only static database. It is used when the current key is not found in `db`, or when `db` returns fewer than `min_candidates` candidates.
- `garbage_expire_days` only affects pruning deleted records during snapshot export; it does not remove data directly from the local LevelDB.
- Existing legacy `predict.db` data can be reused directly as `fallback_db`.
- `min_candidates` only applies after a user-db hit; user-db candidates stay first, and non-duplicate fallback candidates are appended after them.
- `trigger` no longer starts the first prediction round manually. When enabled, it only takes effect after automatic prediction has already hit `max_iterations`; typing the sequence continues the next round from the most recent commit without requiring an intermediate normal commit.
- `max_context_commits: 2` queries the joined text `AB` immediately after two preceding commits `A` and `B`. This works with learned user entries, rules, and the static fallback, while retaining existing two-commit chains and last-commit `B` lookup. A dedicated `A → B → C` training chain is not required: an entry learned with two commits `AB → C` can also predict `C` after separate commits `A`, `B`. Existing rule priority and fallback-fill policies still apply.
- The target `C` is learned only after it is actually committed. With two preceding valid commits, learning records `B → C`, joined-text `AB → C`, and the two-commit chain. Preceding text alone cannot teach a target absent from learning, rules, and dictionaries. Setting the limit to `1` disables two-commit lookup without deleting records or disabling learning; values above `2` still use only the last two commits.
- In learnable mode, mixed Chinese/English queries try the original spelling, ASCII lowercase, uppercase, and title case, together with compact and spaced Chinese/English boundaries. For example, `Android平台`, `Android 平台`, `android 平台`, and `ANDROID平台` can find the same learned entries, rules, and static fallback entries. `new york 平台` can find `New York平台`, while `newyork 平台` cannot. This applies only to text containing both ASCII letters and Chinese characters, preserves spaces within English phrases, and does not provide arbitrary Unicode or brand-name case folding. Ordinary commits and lookups do not write extra alias learning records or migrate or merge existing query keys. Deletion writes markers for query variants in the current scene so another spelling does not make the deleted word reappear.
- Learned candidates share one ranking: most recently learned first, then context specificity, commit count, and candidate text for ties within the same second. Single-commit results no longer reserve the first position, and contextual results are not limited to two promotion slots.
- `recent_learning_seconds` applies equally to single and contextual learning. It controls promotion before auto-priority rules, not record expiration. Two hours is a configurable default, not an empirically established optimum.
- Punctuation, raw input, and passthrough records stop joined-text and chain lookup. The predictor learns original candidate text through simplified/traditional filters while preserving displayed shared history.
- `max_commit_interval_seconds` defaults to `10` and measures adjacent commits with a monotonic clock. A gap greater than the threshold prevents learning or querying joined, chained, and scene-history associations across that gap; lookup for the latest commit still works. This is not a total history-age limit: commits nine seconds apart remain connected. Zero or negative disables only the time limit; punctuation and other existing boundaries still apply. Only the predictor's private context is trimmed; shared history and previously learned records remain intact.
- Deleting a prediction marks query and chain keys only in the current scene, suppressing matching learned, inherited, rule, and static fallback candidates there without modifying other scenes. Deleting an inherited general word in a specific scene leaves its general record intact. Relearning in that scene and context restores the word. General deletions are inherited with general records but do not override words independently learned in another scene.
- `user_rule_priority: high` puts custom rules first; `auto` puts recent learned candidates before rules; `low` inserts custom rules starting at the fifth position, or appends them when fewer than four candidates precede them. A selected rule can subsequently rise as a learned candidate.

4. Configure `predict_trigger_rules` (optional)

`predict_trigger_rules` is a map with two keys:

- **`calendar_data`**: calendar data file (`.yaml` suffix) in the user data directory; loads solar terms and holiday data
- **`rules`**: list of rule entries — each item is either a string (references a rules file) or an inline rule map

```yaml
# In *.custom.yaml
patch:
  predict_trigger_rules:
    calendar_data: custom_calendar.yaml  # load calendar data (solar terms / holidays)
    rules:
      - my_work_rules.yaml               # loaded from user data directory
      - my_chat_rules.yaml
      - trigger: 今天                    # inline rule, can be mixed with file references
        hour_min: 6
        hour_max: 12
        candidates: [早上, 上午]
```

External rules file format (recommended):

```yaml
# my_work_rules.yaml (in Rime user data directory)
patch:
  rules/+:
    - trigger: 请查收
      candidates: [附件, 邮件]
    - trigger: 麻烦你
      candidates: [确认一下, 尽快处理]
```

The plugin ships a `custom_calendar.yaml` template. Copy it to the Rime user data directory and edit as needed.

5. Deploy and use it.

## Synchronization and migration

Prediction databases carry the `predictdb` metadata type and are owned by `predict_data_sync`. The ordinary user dictionary manager skips them and rejects restores into them. Snapshot names are `predict.userdb.txt` and `predict_context.userdb.txt`; ownership checks and task order isolate them. Custom database names produce corresponding snapshot names. Update all devices to obtain the ownership and merge fixes.

The first open atomically merges duplicate words under each exact query. Queries are never trimmed: `想` and `想 ` remain distinct. Historical space aliases cannot safely be distinguished from legitimate queries and are preserved. Snapshot conflicts select one complete record by timestamp, with deletion winning equal timestamps. Explicit relearning creates a newer version. This still depends on reasonably accurate device clocks; timestamps are not causal clocks.

The snapshots partition database keys: `predict.userdb.txt` exports legacy unscoped text queries and excludes `__scene__:` and `__chain__:` keys; `predict_context.userdb.txt` exports scene-bound text queries (`scene_query`) and context chains (`context_chain`). Since `general` is also a scene, newly learned ordinary queries go into the context snapshot. A `scene_query` can represent one commit or joined text such as `Android平台 → 的`; a chain separately preserves the commit boundaries in `("Android").("平台") → 的`. Export never writes the same database key to both files. Older databases may contain both unscoped and general-scoped versions of the same relationship, making rows in the two files look similar; lookup and synchronization select complete events without adding counts or displaying duplicate candidates.

Chain records in `predict_context.userdb.txt` follow commit order, with double quotes around every context commit and prediction, and tabs separating fields:

```text
context_chain:("问题").("什么")=word:("时候")	scene=general	c=3 d=1.9 t=1796568525
context_chain:("一套").("模板")=word:("系统")	scene=office	c=3 d=1.9 t=1796568599
```

All chain rows use `context_chain` and include `scene`; `scene_context_chain` is no longer exported. Each pair of parentheses preserves one commit boundary. `c/d/t` retain the commit count, weight, and timestamp (`c<0` marks a deletion). Context commits and predictions support mixed Chinese, English, and spaces, for example `context_chain:(" hello 中文 ").(" world  后文 ")=word:("预测 hello  world ")`. Leading, trailing, and repeated spaces and English letter case are preserved; quotes are not part of the text. Existing punctuation boundaries still apply. The ordinary `predict.userdb.txt` and single-query `scene_query` formats are unchanged; newly learned single-query records are scene-bound and use `scene_query` in the context snapshot.

The reader accepts this notation, the old `scene_context_chain` type, earlier unquoted compact notation, and legacy `context_chain_item=...` rows, including mixed quoted and unquoted text. Unscoped records in old databases or snapshots belong to `general`; duplicate general records merge as complete events without adding counts. The next sync exports the new notation without deleting snapshots or resetting learning. Older global records did not retain their original scene, so that origin cannot be reconstructed; they remain general data. Compatibility means that the new plugin reads old formats. Older plugins may reject new rows or ignore `scene`, so update all devices that synchronize scene data.

## Configurable scenes

```yaml
patch:
  predictor/scene_detection:
    enabled: true
    inherit_defaults: true
    fallback: general
    client_apps:
      chat: [telegram, wechat, qq]
      office: [lark]
      programming: [codex]
    options:
      chat: chat_scene
      office: office_scene
      programming: programming_scene
      general: general_scene
    priority: [programming, office, chat, general]
    history_commits: 6
    ascii_heuristic: true
    keywords:
      finance: [报销, 预算, 发票]
      programming: [这个函数, 这个接口, api, sql]
      chat: []
```

Scene resolution is native and requires no Lua: `client_app` matching → enabled scene option → fallback. The default fallback is `general`; set `fallback: keywords` to opt into history and ASCII heuristics. An enabled `general_scene` selects general immediately after application matching and prevents keyword inference. Application matches take precedence over manual scene options.

Every new learned record belongs to the current scene; unspecified, unrecognized, or missing contexts resolve to `general`. General queries only general learning, while other scenes query their own and general records. Office, chat, programming, and custom scenes neither share learned words with one another nor write them back to general. This one-way inheritance applies to single-query, joined-text, and chain learning, independently of configuration inheritance through `inherit_defaults`.

The frontend must supply the `client_app` context property; the engine does not query the operating system's foreground application. Patterns are case-insensitive ASCII literal substrings, not regular expressions. Empty or unmatched application values fall through to the native scene switch below. The application property is read at the next prediction query. Custom scene names cannot contain whitespace, control characters, or `|`. Rules can use `scenes: [finance]` or `tag: scene_finance`.

| Option | Default and effect |
| --- | --- |
| `enabled` | `true`: enables application matching and optional keyword inference. Manual scene options still work when disabled. |
| `inherit_defaults` | `true`: inherits built-in application, option, keyword, and priority mappings. Set false to provide your own mappings. |
| `client_apps` | The mappings shown above. Each list replaces that scene's default patterns; `[]` disables its application matching. |
| `options` | Maps each scene to a boolean Rime option. Custom option names work; an empty string removes a mapping. |
| `priority` | `[programming, office, chat, general]`: resolves overlapping application matches, multiple enabled options, and tied keyword scores. Other configured scenes remain eligible after the listed scenes. |
| `fallback` | `general`, or `keywords` to enable inference when no app or option matches. |
| `history_commits` | `6`, clamped to 0–20 contiguous commits for keyword inference; punctuation, raw, and through-input stop the history. Independent of prediction-chain `max_context_commits`. |
| `ascii_heuristic` | `true`: code-like text and ASCII mode can promote the programming scene during keyword inference. |
| `keywords` | Per-scene literal substring lists, replacing that scene's defaults; `[]` disables its keywords. Used only with `fallback: keywords`. |

Add a native mutually exclusive option group to the schema, for example in a custom patch:

```yaml
patch:
  switches/+:
    - options: [general_scene, chat_scene, office_scene, programming_scene]
      states: [General, Chat, Office, Programming]
      reset: 0
```

The Rime switch group keeps these states mutually exclusive. API callers setting flags individually should do the same; otherwise `priority` resolves conflicts. Combine these examples under a single `patch` map.

## Date predictions and calendar data

In learning mode (`db: predict.userdb`), committing `今天是` directly predicts the local weekday, solar term and holiday names, in that order, with duplicates removed. On 2026-12-07, the result is `星期一`, `大雪`. No per-name tag or candidate rules are needed. Consecutive commits `今天` and `是` also work within `max_context_commits`.

```yaml
patch:
  predictor/predict_trigger_rules:
    inherit_calendar: false
    calendar_data: calendar.yaml
```

Example `calendar.yaml`:

```yaml
solar_terms:
  "12-07": 大雪
  "2026-12-22": 冬至
holidays:
  "2027-02-06": [春节]
recurring_holidays:
  "01-01": [元旦]
```

Calendar files accept `solar_terms` (month-day or full-date keys to names), `holidays` (full-date keys to name lists), and `recurring_holidays` (month-day keys to name lists). Every nonempty name can become a date candidate. Full-date solar terms override month-day entries; an empty full-date value suppresses that year's month-day entry. `inherit_calendar: false` replaces the built-in calendar, while weekdays still come from the local date. Fixed Gregorian holidays can recur across years; lunar holidays and accurate solar terms require annual data. The legacy solar-term month-day table is a compatibility fallback and is not accurate for every year.

Date answers take precedence over learned records, custom phrase rules, static fallback and deletion markers, preventing stale weekdays or solar terms from leaking into today's results. The local date is checked on every trigger. `enable_calendar_prediction` defaults to `true`; set it to `false` to restore ordinary phrase prediction for `今天是`. `enable_builtin_rules: false` only disables built-in phrase rules. Static-only mode (`db: predict.db`) does not enable calendar prediction.

Other triggers can still use calendar tags as rule constraints. The broad `holiday` and `chinese_solar` tags describe categories; holiday-specific phrases should match precise names such as `元旦`, `五一`, `清明`, or `冬至`. The `holiday_greeting` template defaults to `calendar_only: true`; set it to `false` explicitly for unconditional phrase generation. Invalid or incomplete month-day ranges do not match.

Built-in phrases, calendar tables, weekday names, scene keywords and application mappings live in `src/predict_defaults.cc`, separate from matching and ranking. Updating compiled defaults requires a rebuild. Updating external `calendar.yaml` and reloading the schema requires neither business-code changes nor additional candidate rules. Persisted seed versions live with the default data; changes to existing database contents still need migrations.
