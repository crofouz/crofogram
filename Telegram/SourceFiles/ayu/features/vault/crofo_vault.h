// Crofogram Desktop — Dual-PIN Secret Panel & Hidden Chats Vault.
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

namespace Window {
class SessionController;
} // namespace Window

namespace Main {
class Session;
} // namespace Main

class PeerData;

namespace Crofo::Vault {

[[nodiscard]] bool IsHidden(uint64 peerId);
[[nodiscard]] bool HasPin();
[[nodiscard]] int HiddenCount();

// Dual-PIN Secret Panel state:
// - Normal mode (default / unlocked with normal Local Passcode e.g. 1234):
//   shows regular chats; secret chats are hidden from BOTH chat list and search.
// - Secret mode (unlocked with Secret Panel PIN e.g. 2222):
//   shows ONLY secret chats; regular chats are hidden from BOTH chat list and search.
[[nodiscard]] bool IsSecretMode();
[[nodiscard]] bool IsPeerAllowedInCurrentMode(uint64 peerId);
[[nodiscard]] bool MatchesSecretPin(const QString &pin);
[[nodiscard]] QByteArray UnwrapRealPasscode(const QString &secretPin);
void OnRealPasscodeVerified(const QByteArray &realPasscode);
void SetSecretMode(bool secretMode);
void RefreshSessionChats(not_null<Main::Session*> session);
void RefreshAllSessions();

[[nodiscard]] QString LabelVaultTitle();
[[nodiscard]] QString LabelHideAction();
[[nodiscard]] QString LabelUnhideAction();

void PromptAndHide(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);
void UnhidePeer(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);
void OpenVault(not_null<Window::SessionController*> controller);
void ChangePin(not_null<Window::SessionController*> controller);

} // namespace Crofo::Vault
