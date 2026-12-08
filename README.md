# librime-predict-leveldb

中文说明 | [English](README.en.md)

基于提交历史预测下一个词的 librime 插件。

这是 `rime/librime-predict` 的一个改版，使用 `predict.userdb` 作为可学习用户库，并支持 `predict.db` 作为只读后备预测库。

## 用法

1. 在 `*.schema.yaml` 中，把 `predictor` 加到 `engine/processors` 里并放在 `key_binder` 之前，把 `predict_translator` 加到 `engine/translators` 里

也可以直接用 patch：

```yaml
patch:
  'engine/processors/@before 0': predictor
  'engine/translators/@before 0': predict_translator
```

2. 添加 `prediction` 开关：

```yaml
switches:
  - name: prediction
    states: [ 关闭预测, 开启预测 ]
    reset: 1
```

3. 配置预测器（以下示例启用可学习模式）：

```yaml
predictor:
  trigger: 'jj' # 达到 max_iterations 后，用于续触发下一轮预测的按键序列
  cancel_key: '/' # 额外的关闭预测菜单按键
  db: predict.userdb # .userdb 后缀启用可学习模式；不配置 db 时默认使用上游静态库 predict.db
  fallback_db: predict.db # 静态后备预测库，位于 userdata 目录下  默认值为 'predict.db' 先查 db，再查 fallback_db
  rule_db: predict_rule.db # 规则触发库，位于 user data 目录下  默认值为 'predict_rule.db'
  user_rule_priority: auto # 用户自定义规则候选的优先级策略，可选 high / auto / low，默认 auto
  max_candidates: 5 # 每次最多显示多少个预测候选  默认值为 0，表示显示全部
  max_iterations: 1 # 最多连续预测多少次 默认值为 0，表示不限制
  min_candidates: 2 # 当用户库候选少于该值时，继续从 fallback_db 补足候选
  max_context_commits: 2 # 1：仅单提交查询；2：两段前文拼接查询，并保留链式记录和单提交回退
  # 相邻两次提交超过此间隔就截断关联；恰好等于阈值时仍关联
  # 默认 10 秒，可按习惯在 10–30 秒内调整；0 或负值关闭时间限制
  max_commit_interval_seconds: 10
  recent_learning_seconds: 7200 # 单、双提交学习候选优先于 auto 规则的时间窗口；0 表示关闭近期提升
  garbage_expire_days: 90 # 已删除记录在导出到 predict.userdb.txt 时的保留天数，0 表示永不清理
```

补充说明：

- 按数据库配置自动选择实现，无需额外兼容开关：`db: predict.userdb`（或其他 `.userdb` 名称）启用可学习模式；`db: predict.db`（或其他非 `.userdb` 名称）使用上游式只读静态预测。未配置 `db` 时默认使用静态 `predict.db`，先查用户目录，再查共享目录。
- 静态模式只按最后一次提交查询静态库，保留 `max_candidates`、`max_iterations` 和 `prediction` 开关，不创建预测 LevelDB 或 SQLite 规则库，也不学习、拼接两段前文或运行场景/日历规则。下文学习、规则和场景配置均适用于可学习模式。
- 显式设置非空的 `predictor/predictdb` 仍可指定用户库，兼容已有的 `predictdb: predict.userdb` 加 `db: predict.db` 双库配置。新配置建议使用 `db: predict.userdb` 加 `fallback_db: predict.db`。
- 可学习模式中的 `db` 会记录用户提交和删除行为。
- `fallback_db` 是只读静态库；当 `db` 中查不到当前 key，或 `db` 的候选数少于 `min_candidates` 时，会作为后备数据源补充候选。
- `garbage_expire_days` 只影响快照导出时的已删除记录清理，不会直接从本地 LevelDB 中删除数据。
- `min_candidates` 只在命中用户库时生效；用户库候选会排在前面，只读库中不重复的候选会追加在后面。
- `trigger` 开启后，仅在自动预测连续达到 `max_iterations` 上限时生效；此时输入该序列会基于最近一次提交结果接续下一轮预测。
- `rule_db` 是 SQLite 规则库，插件会自动建表并灌入内置规则（节气、节假日等标签数据），可与 `predict_trigger_rules` 一起工作。
- `max_context_commits: 2` 在两段前文 `A`、`B` 上屏后立即查询拼接文本 `AB`，用于用户学习库、规则和静态后备库，同时保留已有的双提交链式记录及最后一段 `B` 的回退查询。无需先专门训练 `A → B → C`：例如曾用两次提交学过 `AB → C`，以后分开提交 `A`、`B` 也能预测 `C`。规则和静态后备查询仍遵循原有的优先级、候选补足策略。
- 实际提交目标词 `C` 后，插件才学习它；若前面是两段连续有效提交，会同时记录 `B → C`、拼接文本 `AB → C` 和双提交链。仅凭 `A`、`B` 无法学到从未提交、词库和规则中也没有的 `C`。设为 `1` 只关闭双提交查询，不清除已有记录或关闭学习；大于 `2` 当前也只使用最近两条提交。
- 可学习模式查询中英混排文本时，会尝试原始大小写、ASCII 全小写、全大写及各英文词首字母大写的变体，并尝试去除或添加中英文边界空格。例如 `Android平台`、`Android 平台`、`android 平台` 和 `ANDROID平台` 可命中相同学习记录、规则和静态后备项；`New York平台` 可由 `new york 平台` 查询，但不会匹配 `newyork 平台`。仅对同时含 ASCII 字母和汉字的文本启用，保留英文词组内部空格，不进行任意 Unicode 或品牌拼写的大小写折叠。普通提交和查询不写入额外别名学习记录，也不迁移、合并已有查询键；删除会在当前场景的查询变体上写删除标记，以免换一种写法后再次出现。
- 学习候选按最近学习时间统一排序，不再为单提交固定保留第一位，也不再把双提交限制在第 2～3 位。同一秒内依次比较上下文具体程度、学习次数和候选文本，以保持结果稳定。
- `recent_learning_seconds` 对单、双提交使用同一个窗口，默认两小时。它只决定学习候选是否先于 `auto` 规则显示；超过窗口仍可作为普通学习候选返回，不会删除学习记录。两小时是可调的默认值，不是行业最优参数。
- 标点、原样输入和透传记录会截断拼接及链式上下文。简繁过滤后的候选使用原始候选文本学习，保持共享提交历史中的显示文本不变。
- `max_commit_interval_seconds` 默认 `10`，以单调时钟计算相邻提交间隔。间隔超过阈值后，新的提交不再与此前提交一起学习或用于拼接、链式及场景历史查询；最新一段自身的查询仍有效。它按相邻间隔判断，不是整段历史的总时长；例如每隔 9 秒提交一次，仍可连续关联。设为 `0` 或负值可始终保留时间上的关联，标点等原有边界仍生效。此限制仅裁剪预测器内部上下文，不修改共享提交历史或删除已学习记录。
- 删除预测候选只在当前场景的查询及链式上下文中写入删除标记，屏蔽该场景下同词的学习、继承、规则和静态后备候选，不修改其他场景的记录。在非通用场景删除继承词，不会改动其通用记录。在相应场景和上下文中重新输入该词可恢复学习。通用场景的删除会随通用记录被继承，但不会覆盖其他场景独立学习的同词。
- `user_rule_priority` 控制用户自定义规则候选（通过 `predict_trigger_rules` 配置的规则）在预测菜单中的位置：
  - `high`：始终排在所有候选最前面，不受学习记录影响
  - `auto`（默认）：无近期学习记录时排在最前面；有近期学习记录时，学习候选优先，用户规则候选随后
  - `low`：规则组从第 5 候选位置开始插入，前面不足 4 项时追加在末尾；被选中提交后，该词进入学习库，下次可按学习记录上升

4. 日历数据配置（节气 / 节假日）

日历数据通过独立 YAML 文件提供，在 `predict_trigger_rules` 中用 `calendar_data` 条目引用：

```yaml
predict_trigger_rules:
  calendar_data: custom_calendar.yaml  # 从用户目录加载日历数据
  ...
```

5. `predict_trigger_rules` 完整示例

`predict_trigger_rules` 是一个 map，包含以下两个子键：

- **`calendar_data`**：日历数据文件名（`.yaml` 后缀），从用户目录加载节气 / 节假日数据
- **`rules`**：规则列表，每项可以是字符串（引用规则文件）或内联规则 map

```yaml
# 在 *.custom.yaml 中配置
patch:
  predict_trigger_rules:
    calendar_data: custom_calendar.yaml  # 加载日历数据（节气/节假日）
    rules:
      - my_work_rules.yaml               # 从用户目录加载规则文件
      - my_chat_rules.yaml
      - trigger: 今天                    # 内联规则，与文件引用可混用
        hour_min: 6
        hour_max: 12
        candidates: [早上, 上午]
```

外部规则文件格式（新格式，推荐）：

```yaml
# my_work_rules.yaml（位于 Rime 用户目录）
patch:
  rules/+:
    - trigger: 请查收
      candidates: [附件, 邮件]
    - trigger: 麻烦你
      candidates: [确认一下, 尽快处理]
```

可用标签说明：

- `weekday_0` ~ `weekday_6`：星期日到星期六（0=周日，6=周六）
- `scene_chat`：聊天场景
- `scene_office`：办公场景
- `scene_programming`：编程场景
- `chinese_solar`：节气标签（当天为节气时自动添加）
- `holiday`：节假日标签（当天为节假日时自动添加）

6. 重新部署后即可使用。

## 同步和旧数据迁移

- 预测库使用 `predictdb` 元数据类型，由 `predict_data_sync` 独立同步。普通用户词典管理器会跳过预测库，恢复旧词典快照时也不会覆盖预测库。
- 使用快照名 `predict.userdb.txt` 和 `predict_context.userdb.txt`。同步所有权由库的 `predictdb` 元数据、普通词典管理器的类型检查和任务顺序隔离。使用不同 `db` 名称时，快照名称相应变化；各设备仍应更新插件以获得所有权和合并修复。
- 首次打开旧库时，原子迁移会合并同一查询下文本完全相同的重复候选。查询本身不会裁剪：`想` 和 `想 ` 保持不同，避免误删合法数据。旧同步造成的空格别名无法与合法查询自动区分，因此保留。
- 同步按完整记录的时间戳选择版本，不再分别取各字段最大值；时间戳相同时，删除记录优先。明确重新学习会产生更新版本。设备时间仍需基本准确，时间戳不是跨设备因果时钟。

两份快照按数据库键分流：`predict.userdb.txt` 导出未绑定场景的旧式普通查询键，排除 `__scene__:` 和 `__chain__:`；`predict_context.userdb.txt` 导出带场景的文本查询（`scene_query`）及链式上下文（`context_chain`）。`general` 也属于场景，因此新学习的普通查询也写入上下文快照。`scene_query` 的 query 可以是单次提交，也可以是拼接文本，例如 `Android平台 → 的`；链式记录另行保留 `("Android").("平台") → 的` 的提交边界。导出不会将同一个数据库键重复写入两份快照。旧库若同时有未绑定场景和 `general` 的同一关系，两份快照可能看起来相似；查询和同步按完整事件选择记录，不累加次数或重复展示候选。

`predict_context.userdb.txt` 中的链式记录按提交顺序写成 `("前文").("后文")=word:("预测词")`，每段前文和预测词都使用双引号包裹，字段之间仍使用制表符：

```text
context_chain:("问题").("什么")=word:("时候")	scene=general	c=3 d=1.9 t=1796568525
context_chain:("一套").("模板")=word:("系统")	scene=office	c=3 d=1.9 t=1796568599
```

链式记录统一使用 `context_chain`，始终写出 `scene`，不再导出 `scene_context_chain`。每个括号保留一次提交的边界，`c/d/t` 分别保留提交次数、权重和时间戳（`c<0` 为删除标记）。前文和预测词都支持中文、英文及空格混排，例如 `context_chain:(" hello 中文 ").(" world  后文 ")=word:("预测 hello  world ")`；首尾空格、连续空格和英文大小写均原样保留，引号不会成为文本内容。原有标点边界规则保持不变。普通 `predict.userdb.txt` 和单段 `scene_query` 的格式不变；新学习的单段记录也绑定场景，写入上下文快照中的 `scene_query`。

新版同时读取上述写法、旧类型 `scene_context_chain`、此前未加引号的紧凑写法和旧版 `context_chain_item=...` 写法，也可以混用带引号及不带引号的文本。旧库或快照中未绑定场景的记录一律作为 `general`；与已有通用记录重复时按完整事件合并，不累加次数。旧数据在下一次同步导出时转换，无需删除旧快照或重置学习库。旧版写入全局记录时没有保留其来源场景，无法事后准确分离，按通用数据保留。兼容方向是“新版读取旧格式”；旧插件可能无法读取新记录或忽略 `scene`，使用场景数据同步的设备应一起更新插件。

## 配置场景识别

```yaml
patch:
  predictor/scene_detection:
    enabled: true
    inherit_defaults: true
    fallback: general       # 无应用匹配和场景开关时，默认通用
    client_apps:            # 不区分 ASCII 大小写的字面子串，不是正则
      chat: [telegram, wechat, qq]
      office: [lark]
      programming: [codex]
    options:                # 场景名 → Rime 布尔 option 名
      chat: chat_scene
      office: office_scene
      programming: programming_scene
      general: general_scene
    priority: [programming, office, chat, general]
    history_commits: 6       # 仅 fallback: keywords 时使用，范围 0–20
    ascii_heuristic: true
    keywords:
      finance: [报销, 预算, 发票]
      programming: [这个函数, 这个接口, api, sql]
      chat: []              # 替换该场景的默认关键词为空列表
```

以上判断由原生插件完成，无需 Lua 脚本。优先级为：`client_app` 应用匹配 → 已开启的场景 option → 后备策略。默认后备为 `general`；只有显式设置 `fallback: keywords` 才根据最近提交和 ASCII 特征继续推断。`general_scene: true` 也会直接选择通用场景，不进入关键词推断；但应用匹配优先于场景开关。

每条新学习记录都绑定当前场景；未指定、无法判定或没有上下文时归入 `general`。通用场景只查询通用学习数据，其他场景查询自身与通用数据；办公、聊天、编程及自定义场景之间不会互相共享学习词，也不会反向写入通用场景。此单向继承同时适用于单段、拼接文本和链式预测，与 `inherit_defaults` 的配置继承无关。

插件读取前端传入的上下文属性 `client_app`，不会自行访问系统的前台应用。前端未提供、值为空或没有匹配时仍可使用下方的原生场景开关。应用属性在下一次预测查询时读取。场景名称支持自定义，但不能包含空白、控制字符或 `|`；规则可用 `scenes: [finance]` 或 `tag: scene_finance` 限定场景。

| 配置项 | 默认值和作用 |
| --- | --- |
| `enabled` | `true`；启用应用匹配和可选关键词推断。设为 `false` 时，手动 option 仍有效。 |
| `inherit_defaults` | `true`；继承内置应用映射、option 映射、关键词及优先顺序。设为 `false` 后只使用自己配置的映射。 |
| `client_apps` | 默认 Telegram / WeChat / qq → chat，lark → office，codex → programming。每个场景的列表替换该场景的默认列表，`[]` 禁用该场景的应用匹配。 |
| `options` | 场景到布尔 option 的映射，默认如示例。可映射自定义 option；空字符串移除该场景的映射。 |
| `priority` | 默认 `[programming, office, chat, general]`；多个应用规则命中、多个 option 同时为真或关键词得分相同时，按此顺序决定。未列出的已配置场景仍追加参与判断。 |
| `fallback` | `general`；也可设为 `keywords`。应用未命中且没有已开启的场景 option 时才使用。 |
| `history_commits` | `6`，范围 `0–20`；关键词推断最多检查的连续提交数，遇标点、raw、thru 停止。与 `max_context_commits` 的预测链长度无关。 |
| `ascii_heuristic` | `true`；关键词后备模式中，代码形态和 ASCII 模式可给编程场景加分。 |
| `keywords` | 各场景的字面子串关键词；列表按场景替换，`[]` 禁用该场景的关键词。仅在 `fallback: keywords` 时使用。 |

在方案的 `switches` 中追加一个原生多值开关，例如在 `.custom.yaml` 中：

```yaml
patch:
  switches/+:
    - options: [general_scene, chat_scene, office_scene, programming_scene]
      states: [通用, 聊天, 办公, 编程]
      reset: 0
```

这四个 option 是同一组互斥状态；选择一个会关闭同组其他状态。通过 API 分别设置 option 时，调用方应自行保持互斥；意外同时开启时按 `priority` 选择。上面两个 `patch` 示例应合并在同一个 `patch` 下。

## 日期预测与日历数据

在可学习模式（`db: predict.userdb`）下，上屏“今天是”会直接得到设备本地日期对应的星期、节气和节假日名称，顺序为星期、节气、节假日，自动去重。例如 2026-12-07 得到 `星期一`、`大雪`。不需要为每个名称追加 `tag` 或候选规则；连续上屏“今天”“是”也可触发，受 `max_context_commits` 限制。

```yaml
patch:
  predictor/predict_trigger_rules:
    inherit_calendar: false
    calendar_data: calendar.yaml
```

对应的 `calendar.yaml`：

```yaml
solar_terms:
  "12-07": 大雪
  "2026-12-22": 冬至
holidays:
  "2027-02-06": [春节]
recurring_holidays:
  "01-01": [元旦]
```

日历文件支持 `solar_terms`（`MM-DD` 或 `YYYY-MM-DD` 到节气名称）、`holidays`（`YYYY-MM-DD` 到名称列表）和 `recurring_holidays`（`MM-DD` 到名称列表）。列表中的每个非空名称都可成为“今天是”的候选。同一天的年度节气条目优先于通用月日条目，年度值设为空字符串可屏蔽当年的通用条目。`inherit_calendar: false` 只使用外部日历；星期仍由本地日期计算。内置固定公历节日支持跨年重复；农历节日和准确节气日期应提供年度日历，旧版内置节气月日表仅作兼容后备，不保证每年准确。

日期回答优先于学习记录、自定义词句规则和静态后备库，避免旧记录中的错误星期、节气和删除标记影响当天结果。每次触发都会重新读取本地日期。`enable_calendar_prediction` 默认 `true`，设为 `false` 后“今天是”恢复普通词句预测；`enable_builtin_rules: false` 仅关闭内置词句规则。只读模式（`db: predict.db`）不启用日历预测。

其他触发词仍可通过日历标签约束规则。`holiday`、`chinese_solar` 表示当天的类别；具体节日词句应匹配 `元旦`、`五一`、`清明`、`冬至` 等精确名称。`holiday_greeting` 默认仅在对应节日名称存在时匹配；需要无日期限制的词句生成行为时，显式设置 `calendar_only: false`。非法或不完整的月日范围不匹配。

内置词句、节气、节日、星期名称、场景关键词和应用映射集中在 `src/predict_defaults.cc`，匹配与排序代码不再维护这些表。更新内置数据需要重新编译；维护外部 `calendar.yaml` 并重新加载方案即可更新日历，无须修改业务代码或增加候选规则。持久化默认数据的版本与数据集中管理，变更已有数据库内容时仍须配套迁移。
