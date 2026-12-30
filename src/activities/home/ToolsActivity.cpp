#include "ToolsActivity.h"

#if CROSSINK_APP_CAP_SITE_SURVEY

#include <I18n.h>
#include <Memory.h>

#include <iterator>

#include "activities/RemoteActivity.h"
#include "activities/network/CompanionActivity.h"
#include "activities/network/LaraPaperActivity.h"
#include "activities/network/SiteSurveyActivity.h"

namespace {
constexpr StrId toolNames[] = {
    StrId::STR_CHECKLISTS, StrId::STR_SITE_SURVEY,
#if CROSSINK_APP_CAP_LARAPAPER
    StrId::STR_LARAPAPER,
#endif
#if CROSSINK_APP_CAP_COMPANION
    StrId::STR_COMPANION,
#endif
#if CROSSINK_APP_CAP_BLE_REMOTE
    StrId::STR_BLE_REMOTE,
#endif
};

std::vector<std::string> translatedToolNames() {
  std::vector<std::string> options;
  options.reserve(std::size(toolNames));
  for (const auto toolName : toolNames) {
    options.emplace_back(I18N.get(toolName));
  }
  return options;
}
}  // namespace

ToolsActivity::ToolsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : OptionSelectionActivity(renderer, mappedInput, "Tools", StrId::STR_TOOLS, translatedToolNames(), -1, false,
                              true) {}

void ToolsActivity::onOptionSelected(const uint8_t index) {
  if (index >= std::size(toolNames)) return;

  std::unique_ptr<Activity> activity;
  switch (toolNames[index]) {
    case StrId::STR_CHECKLISTS:
      // This browser preserves its own folder context across reader transitions.
      activityManager.goToChecklists();
      return;
    case StrId::STR_SITE_SURVEY:
      activity = makeUniqueNoThrow<SiteSurveyActivity>(renderer, mappedInput);
      break;
#if CROSSINK_APP_CAP_LARAPAPER
    case StrId::STR_LARAPAPER:
      activity = makeUniqueNoThrow<LaraPaperActivity>(renderer, mappedInput);
      break;
#endif
#if CROSSINK_APP_CAP_COMPANION
    case StrId::STR_COMPANION:
      activity = makeUniqueNoThrow<CompanionActivity>(renderer, mappedInput);
      break;
#endif
#if CROSSINK_APP_CAP_BLE_REMOTE
    case StrId::STR_BLE_REMOTE:
      activity = makeUniqueNoThrow<RemoteActivity>(renderer, mappedInput, false);
      break;
#endif
    default:
      return;
  }
  if (!activity) {
    LOG_ERR("TOOLS", "Tool activity allocation failed");
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
}

#endif
