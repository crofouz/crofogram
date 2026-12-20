// Crofogram Desktop — Hidden Chats Vault (per-chat PIN-locked storage).
#pragma once

namespace Window {
class SessionController;
} // namespace Window

class PeerData;

namespace Crofo::Vault {

[[nodiscard]] bool IsHidden(uint64 peerId);
[[nodiscard]] bool HasPin();
[[nodiscard]] int HiddenCount();

void PromptAndHide(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);
void UnhidePeer(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);
void OpenVault(not_null<Window::SessionController*> controller);
void ChangePin(not_null<Window::SessionController*> controller);

} // namespace Crofo::Vault
