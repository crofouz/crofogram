// Crofogram Desktop — Dual-PIN Secret Panel & Hidden Chats Vault.
#include "ayu/features/vault/crofo_vault.h"

#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "storage/storage_domain.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/rp_widget.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/password_input.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSet>

namespace Crofo::Vault {
namespace {

bool Loaded = false;
bool SecretModeActive = false;
QString PinHash;
QByteArray WrappedRealPasscode;
QByteArray SessionRealPasscode; // In-memory copy captured on normal unlock (never saved plaintext).
QSet<uint64> HiddenPeers;

[[nodiscard]] bool IsUz() {
	const auto id = Lang::GetInstance().id().toLower();
	return id.startsWith(u"uz"_q);
}

[[nodiscard]] bool IsRu() {
	const auto id = Lang::GetInstance().id().toLower();
	return id.startsWith(u"ru"_q);
}

[[nodiscard]] QString Tr(const QString &en, const QString &ru, const QString &uz) {
	if (IsUz()) {
		return uz;
	}
	if (IsRu()) {
		return ru;
	}
	return en;
}

[[nodiscard]] QString StoragePath() {
	return cWorkingDir() + u"crofo_vault.json"_q;
}

[[nodiscard]] QString HashPin(const QString &pin) {
	const auto salted = QStringLiteral("crofo-desktop-vault-v1:") + pin.trimmed();
	return QString::fromLatin1(
		QCryptographicHash::hash(
			salted.toUtf8(),
			QCryptographicHash::Sha256).toHex());
}

[[nodiscard]] QByteArray XorWithPinStream(
		const QByteArray &data,
		const QString &secretPin) {
	if (data.isEmpty() || secretPin.isEmpty()) {
		return {};
	}
	QByteArray out(data.size(), Qt::Uninitialized);
	QByteArray keySeed = (QStringLiteral("crofo-dualpin-wrap-v1:") + secretPin.trimmed()).toUtf8();
	int offset = 0;
	int blockIndex = 0;
	while (offset < data.size()) {
		QByteArray blockInput = keySeed + ':' + QByteArray::number(blockIndex++);
		const auto mask = QCryptographicHash::hash(blockInput, QCryptographicHash::Sha256);
		for (int i = 0; i < mask.size() && offset < data.size(); ++i, ++offset) {
			out[offset] = char(data[offset] ^ mask[i]);
		}
	}
	return out;
}

void EnsureLoaded() {
	if (Loaded) {
		return;
	}
	Loaded = true;
	QFile f(StoragePath());
	if (!f.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto doc = QJsonDocument::fromJson(f.readAll());
	if (!doc.isObject()) {
		return;
	}
	const auto obj = doc.object();
	PinHash = obj.value(u"pin_hash"_q).toString();
	const auto wrappedB64 = obj.value(u"wrapped_passcode"_q).toString();
	if (!wrappedB64.isEmpty()) {
		WrappedRealPasscode = QByteArray::fromBase64(wrappedB64.toLatin1());
	}
	const auto arr = obj.value(u"hidden_peers"_q).toArray();
	for (const auto &v : arr) {
		bool ok = false;
		const auto id = v.toString().toULongLong(&ok);
		if (ok && id != 0) {
			HiddenPeers.insert(id);
		}
	}
}

void Save() {
	QJsonArray arr;
	for (const auto id : std::as_const(HiddenPeers)) {
		arr.append(QString::number(id));
	}
	QJsonObject obj;
	obj.insert(u"pin_hash"_q, PinHash);
	if (!WrappedRealPasscode.isEmpty()) {
		obj.insert(
			u"wrapped_passcode"_q,
			QString::fromLatin1(WrappedRealPasscode.toBase64()));
	}
	obj.insert(u"hidden_peers"_q, arr);
	QFile f(StoragePath());
	if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
		f.close();
	}
}

void ShowSetPinBox(
		not_null<Window::SessionController*> controller,
		Fn<void()> onDone) {
	const auto hasLocalLock = Core::App().domain().local().appLockEnabled();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Set Secret Panel PIN"_q,
			u"Задайте PIN секретной панели"_q,
			u"Maxfiy panel PIN-kodini o‘rnating"_q)));
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(Tr(
					u"Create a Secret PIN (min 4 digits). Enter your normal Telegram passcode to open regular chats, or this Secret PIN to open ONLY hidden chats."_q,
					u"Придумайте секретный PIN (мин. 4 цифры). Обычный пароль откроет обычные чаты, а этот PIN — ТОЛЬКО скрытые чаты."_q,
					u"Kamida 4 xonali Maxfiy PIN yarating. Oddiy parol bilan oddiy chatlar, bu Maxfiy PIN bilan esa FAQAT yashirin chatlar ochiladi."_q)),
				st::boxLabel),
			st::boxRowPadding);
		const auto &fieldSt = st::settingLocalPasscodeInputField;
		const auto wrap = box->addRow(
			object_ptr<Ui::RpWidget>(box),
			st::boxRowPadding);
		wrap->resize(wrap->width(), fieldSt.heightMin);
		const auto input = Ui::CreateChild<Ui::PasswordInput>(
			wrap,
			fieldSt,
			rpl::single(Tr(
				u"Secret Panel PIN (e.g. 2222)"_q,
				u"Секретный PIN (напр. 2222)"_q,
				u"Maxfiy PIN (masalan 2222)"_q)));
		wrap->widthValue(
		) | rpl::on_next([=](int width) {
			input->resize(width, input->height());
			input->moveToLeft(0, 0);
		}, wrap->lifetime());

		Ui::PasswordInput *realInput = nullptr;
		if (hasLocalLock && SessionRealPasscode.isEmpty()) {
			const auto wrap2 = box->addRow(
				object_ptr<Ui::RpWidget>(box),
				st::boxRowPadding);
			wrap2->resize(wrap2->width(), fieldSt.heightMin);
			realInput = Ui::CreateChild<Ui::PasswordInput>(
				wrap2,
				fieldSt,
				rpl::single(Tr(
					u"Current Local Passcode (for Dual-PIN unlock)"_q,
					u"Текущий код-пароль (для входа по 2-му PIN)"_q,
					u"Hozirgi oddiy parol (Dual-PIN kirish uchun)"_q)));
			wrap2->widthValue(
			) | rpl::on_next([=](int width) {
				realInput->resize(width, realInput->height());
				realInput->moveToLeft(0, 0);
			}, wrap2->lifetime());
		}

		box->setFocusCallback([=] {
			input->setFocusFast();
		});
		const auto submit = [=] {
			const auto pin = input->text().trimmed();
			if (pin.size() < 4) {
				input->showError();
				return;
			}
			EnsureLoaded();
			PinHash = HashPin(pin);
			if (!SessionRealPasscode.isEmpty()) {
				WrappedRealPasscode = XorWithPinStream(SessionRealPasscode, pin);
			} else if (realInput && !realInput->text().isEmpty()) {
				WrappedRealPasscode = XorWithPinStream(realInput->text().toUtf8(), pin);
			}
			Save();
			box->closeBox();
			if (onDone) {
				onDone();
			}
		};
		QObject::connect(input, &Ui::PasswordInput::submitted, box, [=] {
			submit();
		});
		if (realInput) {
			QObject::connect(realInput, &Ui::PasswordInput::submitted, box, [=] {
				submit();
			});
		}
		box->addButton(tr::lng_settings_save(), submit);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void ShowEnterPinBox(
		not_null<Window::SessionController*> controller,
		Fn<void()> onSuccess) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(LabelVaultTitle()));
		const auto &fieldSt = st::settingLocalPasscodeInputField;
		const auto wrap = box->addRow(
			object_ptr<Ui::RpWidget>(box),
			st::boxRowPadding);
		wrap->resize(wrap->width(), fieldSt.heightMin);
		const auto input = Ui::CreateChild<Ui::PasswordInput>(
			wrap,
			fieldSt,
			rpl::single(Tr(
				u"Enter Secret Panel PIN"_q,
				u"Введите PIN секретной панели"_q,
				u"Maxfiy panel PIN-kodini kiriting"_q)));
		wrap->widthValue(
		) | rpl::on_next([=](int width) {
			input->resize(width, input->height());
			input->moveToLeft(0, 0);
		}, wrap->lifetime());
		box->setFocusCallback([=] {
			input->setFocusFast();
		});
		const auto submit = [=] {
			EnsureLoaded();
			const auto pin = input->text().trimmed();
			if (PinHash.isEmpty() || HashPin(pin) != PinHash) {
				input->showError();
				input->setText(QString());
				return;
			}
			// If we captured the real passcode earlier in this session and hadn't wrapped it yet, wrap now!
			if (WrappedRealPasscode.isEmpty() && !SessionRealPasscode.isEmpty()) {
				WrappedRealPasscode = XorWithPinStream(SessionRealPasscode, pin);
				Save();
			}
			box->closeBox();
			if (onSuccess) {
				onSuccess();
			}
		};
		QObject::connect(input, &Ui::PasswordInput::submitted, box, [=] {
			submit();
		});
		box->addButton(rpl::single(Tr(
			u"Unlock"_q,
			u"Открыть"_q,
			u"Ochish"_q)), submit);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void ShowVaultListBox(not_null<Window::SessionController*> controller) {
	EnsureLoaded();
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(LabelVaultTitle()));
		box->setWidth(st::boxWidth);

		const auto toggleBtn = box->addRow(
			object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(SecretModeActive
					? Tr(
						u"Exit Secret Panel (Show Normal Chats)"_q,
						u"Выйти из секретной панели (обычные чаты)"_q,
						u"Oddiy panelga qaytish"_q)
					: Tr(
						u"Switch to Secret Panel (Show ONLY Hidden Chats)"_q,
						u"Перейти в секретную панель (только скрытые)"_q,
						u"Maxfiy panelga o‘tish (faqat yashirin chatlar)"_q)),
				st::settingsButtonNoIcon),
			QMargins());
		toggleBtn->setClickedCallback([=] {
			box->closeBox();
			SetSecretMode(!SecretModeActive);
			controller->showToast(SecretModeActive
				? Tr(
					u"Secret Panel active — only hidden chats shown"_q,
					u"Секретная панель активна — показаны только скрытые чаты"_q,
					u"Maxfiy panel yoqildi — faqat yashirin chatlar ko‘rinadi"_q)
				: Tr(
					u"Normal Panel active — hidden chats concealed"_q,
					u"Обычная панель активна — скрытые чаты спрятаны"_q,
					u"Oddiy panelga qaytildi — yashirin chatlar berkitildi"_q));
		});

		if (HiddenPeers.isEmpty()) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(Tr(
						u"No hidden chats yet. Right-click any chat or open chat ⋮ menu and choose \"Hide in Secret Panel\".\n\nTip: Enable Local Passcode (e.g. 1234) in Privacy & Security, and set a different Secret PIN (e.g. 2222) here to unlock directly into Normal or Secret Panel!"_q,
						u"Скрытых чатов пока нет. Нажмите ПКМ на чат или меню ⋮ внутри чата и выберите «Скрыть в секретную панель».\n\nСовет: включите код-пароль (напр. 1234) в Конфиденциальности, и задайте здесь другой PIN (напр. 2222) для входа сразу в обычную или секретную панель!"_q,
						u"Hozircha yashirin chatlar yo‘q. Istalgan chat ustiga o‘ng tugma bosing yoki chat ichidagi ⋮ menyudan «Maxfiy panelga o‘tkazish» ni tanlang.\n\nMaslahat: Maxfiylik bo‘limida oddiy parol (masalan 1234), bu yerda esa boshqa Maxfiy PIN (masalan 2222) qo‘ysangiz, qaysi kodni kiritishingizga qarab darhol kerakli panel ochiladi!"_q)),
					st::boxLabel),
				st::boxRowPadding);
		} else {
			const auto ids = HiddenPeers;
			for (const auto rawId : ids) {
				const auto peer = session->data().peerLoaded(PeerId(rawId));
				const auto title = peer ? peer->name() : QString::number(rawId);
				const auto btn = box->addRow(
					object_ptr<Ui::SettingsButton>(
						box,
						rpl::single(title),
						st::settingsButtonNoIcon),
					QMargins());
				btn->setClickedCallback([=] {
					if (const auto p = session->data().peerLoaded(PeerId(rawId))) {
						box->closeBox();
						controller->showPeerHistory(p);
					}
				});
			}
		}
		box->addButton(rpl::single(Tr(
			u"Change PIN"_q,
			u"Сменить PIN"_q,
			u"PIN-kodni o‘zgartirish"_q)), [=] {
			box->closeBox();
			ChangePin(controller);
		});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace

QString LabelVaultTitle() {
	return Tr(
		u"Secret Panel (Hidden Chats)"_q,
		u"Секретная панель (Скрытые чаты)"_q,
		u"Maxfiy panel (Yashirin chatlar)"_q);
}

QString LabelHideAction() {
	return Tr(
		u"Hide in Secret Panel"_q,
		u"Скрыть в секретную панель"_q,
		u"Maxfiy panelga o‘tkazish"_q);
}

QString LabelUnhideAction() {
	return Tr(
		u"Remove from Secret Panel"_q,
		u"Убрать из секретной панели"_q,
		u"Maxfiy paneldan chiqarish"_q);
}

bool IsHidden(uint64 peerId) {
	EnsureLoaded();
	return HiddenPeers.contains(peerId);
}

bool HasPin() {
	EnsureLoaded();
	return !PinHash.isEmpty();
}

int HiddenCount() {
	EnsureLoaded();
	return HiddenPeers.size();
}

bool IsSecretMode() {
	return SecretModeActive;
}

bool IsPeerAllowedInCurrentMode(uint64 peerId) {
	EnsureLoaded();
	if (SecretModeActive) {
		return HiddenPeers.contains(peerId);
	}
	return !HiddenPeers.contains(peerId);
}

bool MatchesSecretPin(const QString &pin) {
	EnsureLoaded();
	if (PinHash.isEmpty() || pin.trimmed().isEmpty()) {
		return false;
	}
	return HashPin(pin) == PinHash;
}

QByteArray UnwrapRealPasscode(const QString &secretPin) {
	EnsureLoaded();
	if (!MatchesSecretPin(secretPin)) {
		return {};
	}
	if (!WrappedRealPasscode.isEmpty()) {
		return XorWithPinStream(WrappedRealPasscode, secretPin);
	}
	return SessionRealPasscode;
}

void OnRealPasscodeVerified(const QByteArray &realPasscode) {
	if (!realPasscode.isEmpty()) {
		SessionRealPasscode = realPasscode;
	}
}

void RefreshSessionChats(not_null<Main::Session*> session) {
	auto &data = session->data();
	std::vector<not_null<History*>> histories;
	const auto collect = [&](not_null<PeerData*> peer) {
		if (const auto h = data.historyLoaded(peer)) {
			histories.push_back(h);
		}
	};
	data.enumerateUsers([&](not_null<UserData*> u) { collect(u); });
	data.enumerateGroups([&](not_null<PeerData*> g) { collect(g); });
	data.enumerateBroadcasts([&](not_null<ChannelData*> c) { collect(c); });
	for (const auto &h : histories) {
		h->updateChatListExistence();
	}
	data.chatsListChanged(FolderId(0));
}

void RefreshAllSessions() {
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (const auto session = account->maybeSession()) {
			RefreshSessionChats(session);
		}
	}
}

void SetSecretMode(bool secretMode) {
	if (SecretModeActive == secretMode) {
		return;
	}
	SecretModeActive = secretMode;
	RefreshAllSessions();
}

void PromptAndHide(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	const auto peerId = peer->id.value;
	const auto session = &controller->session();
	const auto doHide = [=] {
		EnsureLoaded();
		HiddenPeers.insert(peerId);
		Save();
		if (const auto history = session->data().historyLoaded(PeerId(peerId))) {
			history->updateChatListExistence();
		}
		controller->showToast(Tr(
			u"Chat moved to Secret Panel"_q,
			u"Чат перемещён в секретную панель"_q,
			u"Chat maxfiy panelga o‘tkazildi"_q));
	};
	if (HasPin()) {
		doHide();
	} else {
		ShowSetPinBox(controller, doHide);
	}
}

void UnhidePeer(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	EnsureLoaded();
	HiddenPeers.remove(peer->id.value);
	Save();
	if (const auto history = controller->session().data().historyLoaded(peer->id)) {
		history->updateChatListExistence();
	}
	controller->showToast(Tr(
		u"Chat removed from Secret Panel"_q,
		u"Чат убран из секретной панели"_q,
		u"Chat maxfiy paneldan chiqarildi"_q));
}

void OpenVault(not_null<Window::SessionController*> controller) {
	if (!HasPin()) {
		ShowSetPinBox(controller, [=] {
			ShowVaultListBox(controller);
		});
	} else {
		ShowEnterPinBox(controller, [=] {
			ShowVaultListBox(controller);
		});
	}
}

void ChangePin(not_null<Window::SessionController*> controller) {
	if (!HasPin()) {
		ShowSetPinBox(controller, [=] {
			controller->showToast(Tr(
				u"Secret Panel PIN updated"_q,
				u"PIN секретной панели изменён"_q,
				u"Maxfiy panel PIN-kodi o‘zgartirildi"_q));
		});
	} else {
		ShowEnterPinBox(controller, [=] {
			ShowSetPinBox(controller, [=] {
				controller->showToast(Tr(
					u"Secret Panel PIN updated"_q,
					u"PIN секретной панели изменён"_q,
					u"Maxfiy panel PIN-kodi o‘zgartirildi"_q));
			});
		});
	}
}

} // namespace Crofo::Vault
