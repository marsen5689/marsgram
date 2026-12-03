/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "base/flat_set.h"
#include "rpl/producer.h"
#include "rpl/event_stream.h"

namespace Main {
class Session;
} // namespace Main

namespace Data {

struct CollectiblePrice {
	uint64 cryptoAmount = 0;
	QString cryptoCurrency = u"TON"_q;
};

class CollectiblePrices final {
public:
	CollectiblePrices();

	[[nodiscard]] std::optional<CollectiblePrice> lookup(const QString &username) const;
	void resolve(not_null<Main::Session*> session, const QString &username);
	void save(const QString &username, uint64 cryptoAmount, const QString &cryptoCurrency);
	[[nodiscard]] rpl::producer<QString> updated() const;

private:
	void loadFromDisk();
	void saveToDisk();

	mutable base::flat_map<QString, CollectiblePrice> _cache;
	base::flat_set<QString> _requesting;
	base::flat_set<QString> _notCollectible;
	rpl::event_stream<QString> _updated;
	mutable bool _loaded = false;
};

[[nodiscard]] CollectiblePrices &GetCollectiblePrices();

struct Username final {
	QString username;
	bool active = false;
	bool editable = false;
};

using Usernames = std::vector<Username>;

class UsernamesInfo final {
public:
	UsernamesInfo();

	void setUsername(const QString &username);
	void setUsernames(const Usernames &usernames);

	[[nodiscard]] QString username() const;
	[[nodiscard]] QString editableUsername() const;
	[[nodiscard]] const std::vector<QString> &usernames() const;
	[[nodiscard]] bool isEditable(const QString &username) const;

private:
	std::vector<QString> _usernames;
	int _indexEditableUsername = -1;

};

} // namespace Data
