#pragma once

#include <windows.h>

#include "url_policy.h"

namespace hnknta2::ui {

void ShowShareDialog(HWND owner, const SharePayload& payload);

}  // namespace hnknta2::ui
