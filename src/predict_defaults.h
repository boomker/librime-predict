#ifndef RIME_PREDICT_DEFAULTS_H_
#define RIME_PREDICT_DEFAULTS_H_

#include <rime/common.h>

namespace rime {

struct TriggerRule;

// Persisted seed versions belong to the data they version. Bump these when
// changing database defaults, and add any required migration in the loader.
constexpr int kTriggerRulesVersion = 4;
constexpr int kHolidaysVersion = 2;

const vector<TriggerRule>& builtin_rules();
const map<string, vector<string>>& builtin_holidays();
const map<string, string>& builtin_solar_terms();
const map<string, vector<string>>& builtin_recurring_holidays();
const string& builtin_calendar_trigger();
const vector<string>& builtin_weekdays();
const map<string, vector<string>>& builtin_scene_keywords();
const map<string, vector<string>>& builtin_scene_client_apps();
const map<string, string>& builtin_scene_options();
const vector<string>& builtin_scene_priority();

}  // namespace rime

#endif  // RIME_PREDICT_DEFAULTS_H_
