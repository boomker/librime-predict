#include "predict_defaults.h"

#include "rule_trigger_engine.h"

namespace rime {

// Immutable compatibility defaults. User calendar/configuration files override
// these tables; matching, ranking and database migrations live in the engines.
const vector<TriggerRule>& builtin_rules() {
  static const vector<TriggerRule> kRules = {
      // Time-based rules.
      {"今天", 6, 12, -1, "", "早上", 10, false},
      {"今天", 6, 12, -1, "", "上午", 9, false},
      {"今天", 12, 14, -1, "", "中午", 10, false},
      {"今天", 12, 14, -1, "", "午饭", 9, false},
      {"今天", 14, 18, -1, "", "下午", 10, false},
      {"今天", 18, 24, -1, "", "晚上", 10, false},
      // Legacy rules, also available when direct calendar prediction is
      // disabled.
      {"今天是", -1, -1, -1, "清明", "清明节", 10, false},
      {"今天是", -1, -1, -1, "冬至", "冬至", 10, false},
      {"今天是", -1, -1, -1, "五一", "五一", 10, false},
      {"今天是", -1, -1, -1, "元旦", "元旦", 10, false},
      {"今天是", -1, -1, 0, "weekday_0", "星期天", 9, false},
      {"今天是", -1, -1, 6, "weekday_6", "星期六", 9, false},
      // Office.
      {"请查收", -1, -1, -1, "scene_office", "附件", 10, false},
      {"请查收", -1, -1, -1, "scene_office", "谢谢", 9, false},
      {"麻烦你", -1, -1, -1, "scene_office", "确认一下", 10, false},
      {"麻烦你", -1, -1, -1, "scene_office", "尽快处理", 9, false},
      // Chat.
      {"哈哈", -1, -1, -1, "scene_chat", "确实", 10, false},
      {"哈哈", -1, -1, -1, "scene_chat", "太有意思了", 9, false},
      {"晚安", -1, -1, -1, "scene_chat", "好梦", 10, false},
      {"晚安", -1, -1, -1, "scene_chat", "早点休息", 9, false},
      // Programming.
      {"这个函数", -1, -1, -1, "scene_programming", "返回值", 9, false},
      {"这个函数", -1, -1, -1, "scene_programming", "需要重构", 10, false},
      {"这个接口", -1, -1, -1, "scene_programming", "需要联调", 10, false},
      {"这个接口", -1, -1, -1, "scene_programming", "返回的数据", 9, false},
      // Sentence patterns.
      {"希望你", -1, -1, -1, "", "一切顺利", 10, false},
      {"希望你", -1, -1, -1, "", "身体健康", 9, false},
      {"希望你", -1, -1, -1, "", "开心快乐", 8, false},
      {"希望你", -1, -1, -1, "", "早日康复", 7, false},
      {"不好意思", -1, -1, -1, "", "打扰了", 10, false},
      {"不好意思", -1, -1, -1, "", "麻烦你", 9, false},
      {"不好意思", -1, -1, -1, "", "迟到了", 8, false},
      {"不好意思", -1, -1, -1, "", "占用了您的时间", 7, false},
      {"请问", -1, -1, -1, "", "一下", 10, false},
      {"请问", -1, -1, -1, "", "能否", 9, false},
      {"请问", -1, -1, -1, "", "是否", 8, false},
      {"请问", -1, -1, -1, "", "贵姓", 7, false},
      {"需要", -1, -1, -1, "", "帮忙", 10, false},
      {"需要", -1, -1, -1, "", "确认", 9, false},
      {"需要", -1, -1, -1, "", "提交", 8, false},
      {"需要", -1, -1, -1, "", "审批", 7, false},
      // People, places and measures.
      {"妈妈", -1, -1, -1, "", "节日快乐", 9, false},
      {"妈妈", -1, -1, -1, "", "身体健康", 8, false},
      {"爸爸", -1, -1, -1, "", "辛苦了", 10, false},
      {"爸爸", -1, -1, -1, "", "注意身体", 9, false},
      {"老师", -1, -1, -1, "", "您辛苦了", 10, false},
      {"北京", -1, -1, -1, "", "出差", 10, false},
      {"北京", -1, -1, -1, "", "旅游", 9, false},
      {"一个", -1, -1, -1, "", "月", 10, false},
      {"三个", -1, -1, -1, "", "人", 8, false},
      {"三个", -1, -1, -1, "", "小时", 10, false},
      {"一个", -1, -1, -1, "", "星期", 9, false},
      {"三个", -1, -1, -1, "", "方案", 7, false},
      {"五个", -1, -1, -1, "", "工作日", 10, false},
      // Dialogue and weather.
      {"真的", -1, -1, -1, "", "吗", 10, false},
      {"真的", -1, -1, -1, "", "啊", 9, false},
      {"太", -1, -1, -1, "", "夸张了", 9, false},
      {"好烦", -1, -1, -1, "", "啊", 10, false},
      {"好烦", -1, -1, -1, "", "呀", 9, false},
      {"天气", -1, -1, -1, "", "晴", 10, false},
      {"天气", -1, -1, -1, "", "很好", 9, false},
      {"天气", -1, -1, -1, "", "很糟糕", 8, false},
      {"温度", -1, -1, -1, "", "太高了", 9, false},
      {"出门", -1, -1, -1, "", "要带伞", 10, false},
      {"出门", -1, -1, -1, "", "穿外套", 9, false},
      {"谢谢", -1, -1, -1, "", "辛苦了", 8, false},
      {"好的", -1, -1, -1, "", "没问题", 9, false},
      {"好的", -1, -1, -1, "", "收到", 8, false},
      {"没问题", -1, -1, -1, "", "好的", 9, false},
  };
  return kRules;
}

const map<string, vector<string>>& builtin_holidays() {
  static const map<string, vector<string>> kHolidays = {
      {"2026-01-01", {"元旦", "新年"}},
      {"2026-02-16", {"除夕", "春节"}},
      {"2026-02-17", {"春节", "新年", "假期"}},
      {"2026-02-18", {"春节", "新年", "假期"}},
      {"2026-04-04", {"清明节", "清明", "假期"}},
      {"2026-04-05", {"清明节", "清明", "假期"}},
      {"2026-04-06", {"清明节", "清明", "假期"}},
      {"2026-05-01", {"劳动节", "五一", "假期"}},
      {"2026-05-02", {"劳动节", "五一", "假期"}},
      {"2026-05-03", {"劳动节", "五一", "假期"}},
      {"2026-05-04", {"劳动节", "五一", "假期"}},
      {"2026-05-05", {"劳动节", "五一", "假期"}},
      {"2026-06-19", {"端午节", "端午"}},
      {"2026-09-25", {"中秋节", "中秋", "团圆"}},
      {"2026-10-01", {"国庆节", "十一", "假期"}},
      {"2026-10-02", {"国庆节", "十一", "假期"}},
      {"2026-10-03", {"国庆节", "十一", "假期"}},
      {"2026-10-04", {"国庆节", "十一", "假期"}},
      {"2026-10-05", {"国庆节", "十一", "假期"}},
      {"2026-10-06", {"国庆节", "十一", "假期"}},
      {"2026-10-07", {"国庆节", "十一", "假期"}},
      {"2026-02-14", {"情人节", "爱", "浪漫"}},
      {"2026-04-01", {"愚人节", "玩笑", "整蛊"}},
      {"2026-04-05", {"复活节", " Easter"}},
      {"2026-04-06", {"复活节", " Easter"}},
      {"2026-05-10", {"母亲节", "妈妈", "感恩"}},
      {"2026-06-21", {"父亲节", "爸爸", "感恩"}},
      {"2026-10-31", {"万圣节", "不给糖就捣蛋", "鬼节"}},
      {"2026-11-26", {"感恩节", "火鸡", "团圆"}},
      {"2026-12-25", {"圣诞节", "圣诞", "圣诞快乐"}},
      {"2026-12-31", {"跨年夜", "新年", "除夕"}},
  };
  return kHolidays;
}

const map<string, string>& builtin_solar_terms() {
  static const map<string, string> kSolarTerms = {
      {"02-04", "立春"}, {"02-19", "雨水"}, {"03-06", "惊蛰"},
      {"03-20", "春分"}, {"04-04", "清明"}, {"04-05", "清明"},
      {"04-20", "谷雨"}, {"05-06", "立夏"}, {"05-21", "小满"},
      {"06-06", "芒种"}, {"06-21", "夏至"}, {"07-07", "小暑"},
      {"07-23", "大暑"}, {"08-07", "立秋"}, {"08-23", "处暑"},
      {"09-08", "白露"}, {"09-23", "秋分"}, {"10-08", "寒露"},
      {"10-23", "霜降"}, {"11-07", "立冬"}, {"11-22", "小雪"},
      {"12-07", "大雪"}, {"12-22", "冬至"},
  };
  return kSolarTerms;
}

const map<string, vector<string>>& builtin_recurring_holidays() {
  static const map<string, vector<string>> kHolidays = {
      {"01-01", {"元旦"}},
      {"05-01", {"劳动节", "五一"}},
      {"10-01", {"国庆节"}}};
  return kHolidays;
}

const string& builtin_calendar_trigger() {
  static const string kTrigger = "今天是";
  return kTrigger;
}

const vector<string>& builtin_weekdays() {
  static const vector<string> kWeekdays = {
      "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"};
  return kWeekdays;
}

const map<string, vector<string>>& builtin_scene_keywords() {
  static const map<string, vector<string>> kKeywords = {
      {"programming",
       {"::",     "->",      "()",    "{}",      "[]",       "#include",
        "null",   "nullptr", "todo",  "fixme",   "return",   "const ",
        "class ", "struct ", "bool ", "int ",    "string ",  "vector<",
        "map<",   "if (",    "for (", "while (", "json",     "api",
        "sql",    "http",    "cpp",   "python",  "这个函数", "这个接口"}},
      {"office",
       {"会议", "审批", "请查收", "附件", "邮件", "汇报", "方案", "计划",
        "进度", "排期", "合同", "报表", "客户", "确认一下", "尽快处理", "知悉",
        "烦请", "辛苦了"}},
      {"chat",
       {"哈哈", "晚安", "早安", "在吗", "收到啦", "么么哒", "谢谢你", "想你",
        "吃饭", "睡觉", "周末", "好呀", "表情", "开心", "哭", "呀", "呢", "嘛",
        "吧"}}};
  return kKeywords;
}

const map<string, vector<string>>& builtin_scene_client_apps() {
  static const map<string, vector<string>> kApps = {
      {"chat", {"telegram", "wechat", "qq"}},
      {"office", {"lark"}},
      {"programming", {"codex"}}};
  return kApps;
}

const map<string, string>& builtin_scene_options() {
  static const map<string, string> kOptions = {
      {"chat", "chat_scene"},
      {"office", "office_scene"},
      {"programming", "programming_scene"},
      {"general", "general_scene"}};
  return kOptions;
}

const vector<string>& builtin_scene_priority() {
  static const vector<string> kPriority = {"programming", "office", "chat",
                                           "general"};
  return kPriority;
}

}  // namespace rime
