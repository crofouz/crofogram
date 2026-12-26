// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/utils/rc_manager.h"

#include "ayu/ayu_settings.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTimer>

#include <chrono>

namespace {

constexpr auto kPrimaryUrl = "https://crofo.uz/version.json";
constexpr auto kExteraUrl = "http://144.91.94.94/version.json";
constexpr auto kFetchTimeout = std::chrono::seconds(15);
constexpr auto kRefreshInterval = 60 * 60 * 1000;

void ReadNonEmptyString(
		const QJsonObject &root,
		const QString &key,
		QString &to) {
	const auto value = root.value(key).toString();
	if (!value.isEmpty()) {
		to = value;
	}
}

} // namespace

std::unordered_set<ID> default_developers = {
	8413367252
};

std::unordered_set<ID> default_channels = {
	4423065541, 1645699549, 2001739482
};

void RCManager::start() {
	DEBUG_LOG(("RCManager: starting Crofogram badge sync"));
	_manager = std::make_unique<QNetworkAccessManager>();

	_timer = new QTimer(this);
	connect(_timer, &QTimer::timeout, this, &RCManager::makeRequest);

	AyuSettings::getInstance().reduceNetworkActivityValue(
	) | rpl::on_next([=](bool disabled) {
		if (disabled) {
			_timer->stop();
			clearSentRequest();
		} else {
			makeRequest();
			_timer->start(kRefreshInterval);
		}
	}, _lifetime);
}

void RCManager::makeRequest() {
	_retryAttempted = false;
	sendRequest();
}

void RCManager::sendRequest() {
	if (!_manager) {
		return;
	}

	const auto url = QString::fromLatin1(_useExteraFallback ? kExteraUrl : kPrimaryUrl);
	LOG(("RCManager: requesting map"));

	clearSentRequest();

	auto request = QNetworkRequest(QUrl(url));
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setTransferTimeout(kFetchTimeout);
	_reply = _manager->get(request);
	connect(_reply, &QNetworkReply::finished, this, [=] {
		gotResponse();
	});
	connect(_reply, &QNetworkReply::errorOccurred, this, [=](auto e) {
		gotFailure(e);
	});
}

bool RCManager::tryRetryWithExteraFallback() {
	if (_retryAttempted || _useExteraFallback) {
		return false;
	}
	LOG(("RCManager: switching to extera fallback endpoint"));
	_useExteraFallback = true;
	_retryAttempted = true;
	sendRequest();
	return true;
}

void RCManager::gotResponse() {
	if (!_reply) {
		return;
	}

	const auto response = _reply->readAll();
	clearSentRequest();

	if (!handleResponse(response)) {
		LOG(("RCManager: Error bad map size: %1").arg(response.size()));
		gotFailure(QNetworkReply::UnknownContentError);
	}
}

bool RCManager::handleResponse(const QByteArray &response) {
	try {
		return applyResponse(response);
	} catch (...) {
		LOG(("RCManager: Failed to apply response"));
		return false;
	}
}

bool RCManager::applyResponse(const QByteArray &response) {
	auto error = QJsonParseError{0, QJsonParseError::NoError};
	const auto document = QJsonDocument::fromJson(response, &error);
	if (error.error != QJsonParseError::NoError) {
		LOG(("RCManager: Failed to parse JSON, error: %1"
		).arg(error.errorString()));
		return false;
	}
	if (!document.isObject()) {
		LOG(("RCManager: not an object received in JSON"));
		return false;
	}
	const auto root = document.object();

	const auto developers = root.value("developers").toArray();
	const auto officialChannels = root.value("officialChannels").toArray();
	const auto supporters = root.value("supporters").toArray();
	const auto supporterChannels = root.value("supporterChannels").toArray();
	const auto customBadges = root.value("customBadges").toArray();
	const auto verifiedUsers = root.value("verifiedUsers").toArray();
	const auto crimsonUsers = root.value("crimsonUsers").toArray();

	_developers.clear();
	_officialChannels.clear();
	_supporters.clear();
	_supporterChannels.clear();
	_customBadges.clear();

	for (const auto &developer : developers) {
		if (const auto id = developer.toVariant().toLongLong()) {
			_developers.insert(id);
		}
	}

	for (const auto &channel : officialChannels) {
		if (const auto id = channel.toVariant().toLongLong()) {
			_officialChannels.insert(id);
			if (id < -1000000000000LL) {
				_officialChannels.insert(-id - 1000000000000LL);
			}
		}
	}

	for (const auto &supporter : supporters) {
		if (const auto id = supporter.toVariant().toLongLong()) {
			_supporters.insert(id);
		}
	}

	for (const auto &verified : verifiedUsers) {
		if (const auto id = verified.toVariant().toLongLong()) {
			_supporters.insert(id);
		}
	}

	for (const auto &crimson : crimsonUsers) {
		if (const auto id = crimson.toVariant().toLongLong()) {
			_developers.insert(id);
		}
	}

	for (const auto &channel : supporterChannels) {
		if (const auto id = channel.toVariant().toLongLong()) {
			_supporterChannels.insert(id);
		}
	}

	for (const auto &badge : customBadges) {
		if (!badge.isObject()) {
			continue;
		}
		const auto obj = badge.toObject();
		const auto id = obj.value("id").toVariant().toLongLong();
		if (!id) {
			continue;
		}
		const auto badgeObj = obj.value("badge");
		if (!badgeObj.isObject()) {
			continue;
		}
		const auto badgeData = badgeObj.toObject();
		const auto emojiStatusId = badgeData.value(
			"documentId").toVariant().toLongLong();
		if (!emojiStatusId) {
			continue;
		}
		_customBadges[id] = CustomBadge{
			.emojiStatusId = EmojiStatusId(emojiStatusId),
			.text = badgeData.value("text").toString(),
		};
	}

	ReadNonEmptyString(root, u"donateUsername"_q, _donateUsername);
	ReadNonEmptyString(root, u"donateAmountUsd"_q, _donateAmountUsd);
	ReadNonEmptyString(root, u"donateAmountTon"_q, _donateAmountTon);
	ReadNonEmptyString(root, u"donateAmountRub"_q, _donateAmountRub);

	_initialized = true;

	LOG(("RCManager: Loaded %1 developers, %2 official channels"
	).arg(_developers.size()).arg(_officialChannels.size()));

	return true;
}

void RCManager::gotFailure(QNetworkReply::NetworkError e) {
	LOG(("RCManager: Error %1").arg(e));
	if (tryRetryWithExteraFallback()) {
		LOG(("RCManager: retrying request with extera fallback endpoint"));
		return;
	}
	LOG(("RCManager: no retry left for failed request"));
	if (const auto reply = base::take(_reply)) {
		reply->deleteLater();
	}
}

void RCManager::clearSentRequest() {
	const auto reply = base::take(_reply);
	if (!reply) {
		return;
	}
	disconnect(reply, &QNetworkReply::finished, nullptr, nullptr);
	disconnect(reply, &QNetworkReply::errorOccurred, nullptr, nullptr);
	reply->abort();
	reply->deleteLater();
}

RCManager::~RCManager() {
	_lifetime.destroy();
	clearSentRequest();
	_manager = nullptr;
}
