#pragma once

#include "AppCapabilities.h"

#if CROSSINK_APP_CAP_SITE_SURVEY

#include "activities/util/OptionSelectionActivity.h"

class ToolsActivity final : public OptionSelectionActivity {
 public:
  ToolsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

 private:
  void onOptionSelected(uint8_t index) override;
};

#endif
