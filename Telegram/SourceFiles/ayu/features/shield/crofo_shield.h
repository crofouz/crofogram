// Crofogram Desktop — Crofo Shield AI (Anti-Scam, Phishing & Fake File Analyzer).
#pragma once

#include <QtCore/QString>

class HistoryItem;

namespace Window {
class SessionController;
} // namespace Window

namespace Crofo::Shield {

[[nodiscard]] bool CanAnalyze(HistoryItem *item);
[[nodiscard]] QString LabelCheckAction();
void AnalyzeMessage(
	not_null<Window::SessionController*> controller,
	not_null<HistoryItem*> item);

} // namespace Crofo::Shield
