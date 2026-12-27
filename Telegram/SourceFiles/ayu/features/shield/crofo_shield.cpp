// Crofogram Desktop — Crofo Shield AI (Anti-Scam, Phishing & Fake File Analyzer).
#include "ayu/features/shield/crofo_shield.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mtproto/mtproto_proxy_data.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMessageAuthenticationCode>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Crofo::Shield {
namespace {

constexpr auto kShieldEndpoint = "https://crofo.uz/api/ai/shield";
constexpr auto kAppSecret = "aecf057f8a67e9ddc80e5feab6ffbff9a7aa5971fe14c583";

[[nodiscard]] bool IsUz() {
	return Lang::GetInstance().id().toLower().startsWith(u"uz"_q);
}

[[nodiscard]] bool IsRu() {
	return Lang::GetInstance().id().toLower().startsWith(u"ru"_q);
}

[[nodiscard]] QString ResolveLangCode() {
	if (IsUz()) {
		return u"uz"_q;
	}
	if (IsRu()) {
		return u"ru"_q;
	}
	return u"en"_q;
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

[[nodiscard]] QString ExtractText(not_null<HistoryItem*> item) {
	auto text = item->originalText().text.trimmed();
	if (text.size() > 1800) {
		text = text.left(1800);
	}
	return text;
}

[[nodiscard]] QString ExtractFileName(not_null<HistoryItem*> item) {
	if (const auto media = item->media()) {
		if (const auto doc = media->document()) {
			return doc->filename().trimmed();
		}
	}
	return QString();
}

void ShowVerdictBox(
		not_null<Window::SessionController*> controller,
		const QJsonObject &obj) {
	const auto score = obj.value(u"risk_score"_q).toInt(0);
	const auto level = obj.value(u"level"_q).toString(u"safe"_q);
	const auto category = obj.value(u"category"_q).toString();
	const auto summary = obj.value(u"summary"_q).toString();
	const auto advice = obj.value(u"advice"_q).toString();
	const auto remaining = obj.value(u"remaining_today"_q).toInt(-1);
	const auto reasons = obj.value(u"reasons"_q).toArray();

	QString header;
	if (level == u"danger"_q) {
		header = Tr(
			u"🔴 DANGEROUS • Risk %1%"_q,
			u"🔴 ОПАСНО • Риск %1%"_q,
			u"🔴 XAVFLI • Xavf darajasi %1%"_q).arg(score);
	} else if (level == u"warning"_q) {
		header = Tr(
			u"🟡 SUSPICIOUS • Risk %1%"_q,
			u"🟡 ПОДОЗРИТЕЛЬНО • Риск %1%"_q,
			u"🟡 SHUBHALI • Xavf darajasi %1%"_q).arg(score);
	} else {
		header = Tr(
			u"🟢 SAFE • Risk %1%"_q,
			u"🟢 БЕЗОПАСНО • Риск %1%"_q,
			u"🟢 XAVFSIZ • Xavf darajasi %1%"_q).arg(score);
	}

	QStringList parts;
	parts.append(header);
	if (!category.isEmpty()) {
		parts.append(category);
	}
	if (!summary.isEmpty()) {
		parts.append(QString());
		parts.append(summary);
	}
	if (!reasons.isEmpty()) {
		QStringList bulletLines;
		for (const auto &r : reasons) {
			const auto s = r.toString().trimmed();
			if (!s.isEmpty()) {
				bulletLines.append(u"• "_q + s);
			}
		}
		if (!bulletLines.isEmpty()) {
			parts.append(QString());
			parts.append(bulletLines.join(u"\n"_q));
		}
	}
	if (!advice.isEmpty()) {
		parts.append(QString());
		parts.append(Tr(u"Advice: "_q, u"Рекомендация: "_q, u"Tavsiya: "_q) + advice);
	}
	if (remaining >= 0) {
		parts.append(QString());
		parts.append(Tr(
			u"Remaining checks today: %1"_q,
			u"Осталось проверок сегодня: %1"_q,
			u"Bugungi qolgan tekshiruvlar: %1 ta"_q).arg(remaining));
	}

	const auto bodyText = parts.join(u"\n"_q);
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Crofo Shield AI"_q));
		box->setWidth(st::boxWidth);
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(bodyText),
				st::boxLabel),
			st::boxRowPadding);
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

} // namespace

bool CanAnalyze(HistoryItem *item) {
	if (!item || item->isLocal() || !item->isRegular()) {
		return false;
	}
	return !ExtractText(item).isEmpty() || !ExtractFileName(item).isEmpty();
}

QString LabelCheckAction() {
	return Tr(
		u"Check with Crofo Shield AI"_q,
		u"Проверить в Crofo Shield AI"_q,
		u"Crofo Shield AI bilan tekshirish"_q);
}

void AnalyzeMessage(
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	const auto text = ExtractText(item);
	const auto fileName = ExtractFileName(item);
	if (text.isEmpty() && fileName.isEmpty()) {
		controller->showToast(Tr(
			u"Nothing to analyze in this message"_q,
			u"В этом сообщении нечего проверять"_q,
			u"Bu xabarda tekshirish uchun matn yoki fayl yo‘q"_q));
		return;
	}

	controller->showToast(Tr(
		u"Crofo Shield AI is analyzing..."_q,
		u"Crofo Shield AI проверяет сообщение..."_q,
		u"Crofo Shield AI tekshirmoqda..."_q));

	const auto tgId = qint64(item->history()->session().userId().bare);
	const auto ts = qint64(QDateTime::currentSecsSinceEpoch());
	const auto signInput = QStringLiteral("shield:%1:%2").arg(tgId).arg(ts).toUtf8();
	const auto sig = QString::fromLatin1(
		QMessageAuthenticationCode::hash(
			signInput,
			QByteArray(kAppSecret),
			QCryptographicHash::Sha256).toHex());

	QJsonObject payload;
	payload.insert(u"tg_id"_q, tgId);
	payload.insert(u"ts"_q, ts);
	payload.insert(u"sig"_q, sig);
	payload.insert(u"lang"_q, ResolveLangCode());
	payload.insert(u"is_forwarded"_q, item->Has<HistoryMessageForwarded>());
	payload.insert(u"text"_q, text);
	payload.insert(u"file_name"_q, fileName);

	auto manager = new QNetworkAccessManager();
	const auto &proxySettings = Core::App().settings().proxy();
	if (proxySettings.isEnabled()) {
		const auto proxy = proxySettings.selected();
		if (proxy.type == MTP::ProxyData::Type::Socks5
			|| proxy.type == MTP::ProxyData::Type::Http) {
			manager->setProxy(MTP::ToNetworkProxy(MTP::ToDirectIpProxy(proxy)));
		}
	}

	QNetworkRequest req(QUrl(QString::fromLatin1(kShieldEndpoint)));
	req.setHeader(
		QNetworkRequest::ContentTypeHeader,
		u"application/json; charset=UTF-8"_q);
	req.setTransferTimeout(22000);

	const auto weak = base::make_weak(controller);
	const auto reply = manager->post(
		req,
		QJsonDocument(payload).toJson(QJsonDocument::Compact));

	QObject::connect(reply, &QNetworkReply::finished, manager, [=] {
		const auto statusCode = reply->attribute(
			QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const auto err = reply->error();
		const auto body = reply->readAll();
		reply->deleteLater();
		manager->deleteLater();

		const auto strong = weak.get();
		if (!strong) {
			return;
		}
		if (statusCode == 429) {
			strong->showToast(Tr(
				u"Daily Crofo Shield AI limit reached (20/day)"_q,
				u"Достигнут дневной лимит Crofo Shield AI (20/день)"_q,
				u"Kunlik Crofo Shield AI limiti tugadi (20 ta/kun)"_q));
			return;
		}
		if (err != QNetworkReply::NoError || statusCode != 200) {
			strong->showToast(Tr(
				u"Crofo Shield AI check failed. Please try again."_q,
				u"Ошибка проверки Crofo Shield AI. Попробуйте позже."_q,
				u"Crofo Shield AI tekshiruvida xatolik. Qayta urinib ko‘ring."_q));
			return;
		}
		const auto doc = QJsonDocument::fromJson(body);
		if (!doc.isObject() || !doc.object().value(u"ok"_q).toBool(false)) {
			strong->showToast(Tr(
				u"Crofo Shield AI returned an invalid response."_q,
				u"Некорректный ответ Crofo Shield AI."_q,
				u"Crofo Shield AI noto‘g‘ri javob qaytardi."_q));
			return;
		}
		ShowVerdictBox(strong, doc.object());
	});
}

} // namespace Crofo::Shield
