// Crofogram Desktop — Hidden Chats Vault (per-chat PIN-locked storage).
#include "ayu/features/vault/crofo_vault.h"

#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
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
QString PinHash;
QSet<uint64> HiddenPeers;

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
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Set Vault PIN"_q));
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"Create a PIN (min 4 digits) to protect your hidden chats."_q),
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
			rpl::single(u"New Vault PIN"_q));
		wrap->widthValue(
		) | rpl::on_next([=](int width) {
			input->resize(width, input->height());
			input->moveToLeft(0, 0);
		}, wrap->lifetime());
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
			Save();
			box->closeBox();
			if (onDone) {
				onDone();
			}
		};
		QObject::connect(input, &Ui::PasswordInput::submitted, box, [=] {
			submit();
		});
		box->addButton(tr::lng_settings_save(), submit);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void ShowEnterPinBox(
		not_null<Window::SessionController*> controller,
		Fn<void()> onSuccess) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Hidden Chats Vault"_q));
		const auto &fieldSt = st::settingLocalPasscodeInputField;
		const auto wrap = box->addRow(
			object_ptr<Ui::RpWidget>(box),
			st::boxRowPadding);
		wrap->resize(wrap->width(), fieldSt.heightMin);
		const auto input = Ui::CreateChild<Ui::PasswordInput>(
			wrap,
			fieldSt,
			rpl::single(u"Enter Vault PIN"_q));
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
			box->closeBox();
			if (onSuccess) {
				onSuccess();
			}
		};
		QObject::connect(input, &Ui::PasswordInput::submitted, box, [=] {
			submit();
		});
		box->addButton(rpl::single(u"Unlock"_q), submit);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void ShowVaultListBox(not_null<Window::SessionController*> controller) {
	EnsureLoaded();
	const auto session = &controller->session();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Hidden Chats"_q));
		box->setWidth(st::boxWidth);
		if (HiddenPeers.isEmpty()) {
			box->addRow(
				object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(u"No hidden chats yet. Right-click any chat and choose \"Hide in Vault\"."_q),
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
		box->addButton(rpl::single(u"Change PIN"_q), [=] {
			box->closeBox();
			ChangePin(controller);
		});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace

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
		controller->showToast(u"Chat moved to Hidden Vault"_q);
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
	controller->showToast(u"Chat removed from Hidden Vault"_q);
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
			controller->showToast(u"Vault PIN updated"_q);
		});
	} else {
		ShowEnterPinBox(controller, [=] {
			ShowSetPinBox(controller, [=] {
				controller->showToast(u"Vault PIN updated"_q);
			});
		});
	}
}

} // namespace Crofo::Vault
