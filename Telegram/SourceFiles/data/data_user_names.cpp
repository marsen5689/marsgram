/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_user_names.h"

#include "apiwrap.h"
#include "main/main_session.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QDir>

namespace Data {
namespace {

[[nodiscard]] QString NormalizeKey(QString username) {
	if (username.startsWith('@')) {
		username = username.mid(1);
	}
	return username.toLower();
}

} // namespace

CollectiblePrices::CollectiblePrices() = default;

std::optional<CollectiblePrice> CollectiblePrices::lookup(
		const QString &username) const {
	if (!_loaded) {
		const_cast<CollectiblePrices*>(this)->loadFromDisk();
	}
	const auto key = NormalizeKey(username);
	const auto it = _cache.find(key);
	return (it != _cache.end()) ? std::make_optional(it->second) : std::nullopt;
}

void CollectiblePrices::resolve(
		not_null<Main::Session*> session,
		const QString &username) {
	if (!_loaded) {
		loadFromDisk();
	}
	const auto key = NormalizeKey(username);
	if (key.isEmpty()
		|| _cache.contains(key)
		|| _requesting.contains(key)
		|| _notCollectible.contains(key)) {
		return;
	}
	_requesting.emplace(key);
	session->api().request(MTPfragment_GetCollectibleInfo(
		key.startsWith('+')
			? MTP_inputCollectiblePhone(MTP_string(key))
			: MTP_inputCollectibleUsername(MTP_string(key))
	)).done([=](const MTPfragment_CollectibleInfo &result) {
		const auto &data = result.data();
		_requesting.erase(key);
		save(key, data.vcrypto_amount().v, qs(data.vcrypto_currency()));
	}).fail([=](const MTP::Error &) {
		_requesting.erase(key);
		_notCollectible.emplace(key);
	}).send();
}

void CollectiblePrices::save(
		const QString &username,
		uint64 cryptoAmount,
		const QString &cryptoCurrency) {
	if (!_loaded) {
		loadFromDisk();
	}
	const auto key = NormalizeKey(username);
	if (key.isEmpty()) {
		return;
	}
	const auto currency = cryptoCurrency.isEmpty() ? u"TON"_q : cryptoCurrency;
	const auto it = _cache.find(key);
	const auto changed = (it == _cache.end())
		|| (it->second.cryptoAmount != cryptoAmount)
		|| (it->second.cryptoCurrency != currency);
	_cache[key] = CollectiblePrice{
		.cryptoAmount = cryptoAmount,
		.cryptoCurrency = currency,
	};
	saveToDisk();
	if (changed) {
		_updated.fire_copy(key);
	}
}

rpl::producer<QString> CollectiblePrices::updated() const {
	return _updated.events();
}

void CollectiblePrices::loadFromDisk() {
	_loaded = true;
	const auto path = cWorkingDir() + u"tdata/collectible_prices.json"_q;
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		return;
	}
	const auto root = doc.object();
	for (auto it = root.begin(); it != root.end(); ++it) {
		if (it.value().isObject()) {
			const auto obj = it.value().toObject();
			_cache[it.key()] = CollectiblePrice{
				.cryptoAmount = static_cast<uint64>(obj.value(u"cryptoAmount"_q).toVariant().toULongLong()),
				.cryptoCurrency = obj.value(u"cryptoCurrency"_q).toString(u"TON"_q),
			};
		}
	}
}

void CollectiblePrices::saveToDisk() {
	const auto dir = cWorkingDir() + u"tdata"_q;
	QDir().mkpath(dir);
	const auto path = dir + u"/collectible_prices.json"_q;
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	auto root = QJsonObject();
	for (const auto &[key, val] : _cache) {
		auto item = QJsonObject();
		item.insert(u"cryptoAmount"_q, QString::number(val.cryptoAmount));
		item.insert(u"cryptoCurrency"_q, val.cryptoCurrency);
		root.insert(key, item);
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

CollectiblePrices &GetCollectiblePrices() {
	static auto result = CollectiblePrices();
	return result;
}

UsernamesInfo::UsernamesInfo() = default;

void UsernamesInfo::setUsername(const QString &username) {
	if (_usernames.empty()) {
		if (username.isEmpty()) {
			_indexEditableUsername = -1;
		} else {
			_usernames.push_back(username);
			_indexEditableUsername = 0;
		}
	} else if ((_indexEditableUsername < 0)
			|| (_indexEditableUsername >= _usernames.size())) {
		if (username.isEmpty()) {
			_indexEditableUsername = -1;
		} else {
			_usernames.push_back(username);
			_indexEditableUsername = 0;
		}
	} else if (_usernames[_indexEditableUsername] != username) {
		if (username.isEmpty()) {
			_usernames.erase(begin(_usernames) + _indexEditableUsername);
			_indexEditableUsername = -1;
		} else {
			_usernames[_indexEditableUsername] = username;
		}
	}
}

void UsernamesInfo::setUsernames(const Usernames &usernames) {
	auto editableUsername = QString();
	auto newUsernames = ranges::views::all(
		usernames
	) | ranges::views::filter([&](const Data::Username &username) {
		if (username.editable) {
			editableUsername = username.username;
			return username.active;
		}
		return username.active;
	}) | ranges::views::transform([](const Data::Username &username) {
		return username.username;
	}) | ranges::to_vector;

	if (!ranges::equal(_usernames, newUsernames)) {
		_usernames = std::move(newUsernames);
	}
	if (!editableUsername.isEmpty()) {
		for (auto i = 0; i < _usernames.size(); i++) {
			if (_usernames[i] == editableUsername) {
				_indexEditableUsername = i;
				break;
			}
		}
	} else {
		_indexEditableUsername = -1;
	}
}

QString UsernamesInfo::username() const {
	return _usernames.empty() ? QString() : _usernames.front();
}

QString UsernamesInfo::editableUsername() const {
	return (_indexEditableUsername < 0)
		? QString()
		: _usernames[_indexEditableUsername];
}

const std::vector<QString> &UsernamesInfo::usernames() const {
	return _usernames;
}

bool UsernamesInfo::isEditable(const QString &username) const {
	return (_indexEditableUsername >= 0)
		&& (_indexEditableUsername < _usernames.size())
		&& (_usernames[_indexEditableUsername] == username);
}

} // namespace Data
