/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "core/marsgram_updater.h"

#include "base/platform/base_platform_info.h"
#include "base/timer.h"
#include "core/application.h"
#include "settings.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QRegularExpression>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <filesystem>

#ifndef MARSGRAM_BUILD_NUMBER
#define MARSGRAM_BUILD_NUMBER 0
#endif // MARSGRAM_BUILD_NUMBER

namespace Core {
namespace {

constexpr auto kFirstCheckDelay = 10 * crl::time(1000);
constexpr auto kCheckInterval = 6 * 3600 * crl::time(1000);
constexpr auto kRetryInterval = 3600 * crl::time(1000);
constexpr auto kMaxInfoSize = 1024 * 1024;

const auto kRepository = u"marsen5689/marsgram"_q;

using State = MarsgramUpdateState;

struct Release {
	int build = 0;
	QString url;
	qint64 size = 0;
	QByteArray sha256;
};

[[nodiscard]] QString LatestReleaseUrl() {
	return u"https://api.github.com/repos/%1/releases/latest"_q.arg(
		kRepository);
}

[[nodiscard]] QString DownloadPrefix() {
	return u"https://github.com/%1/releases/download/"_q.arg(kRepository);
}

[[nodiscard]] QString ExecutablePath() {
	return cExeDir() + cExeName();
}

[[nodiscard]] bool Rename(const QString &from, const QString &to) {
	auto error = std::error_code();
	std::filesystem::rename(
		std::filesystem::path(from.toStdWString()),
		std::filesystem::path(to.toStdWString()),
		error);
	return !error;
}

[[nodiscard]] QNetworkRequest PrepareRequest(const QString &url) {
	auto result = QNetworkRequest(QUrl(url));
	result.setRawHeader("User-Agent", "Marsgram");
	result.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		int(QNetworkRequest::NoLessSafeRedirectPolicy));
	return result;
}

[[nodiscard]] Release ParseRelease(const QByteArray &json) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(json, &error);
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		return {};
	}
	const auto object = document.object();
	const auto tag = QRegularExpression(u"^build-(\\d+)$"_q).match(
		object.value(u"tag_name"_q).toString());
	if (!tag.hasMatch()) {
		return {};
	}
	auto result = Release{ .build = tag.captured(1).toInt() };
	const auto hash = QRegularExpression(
		u"sha256[:\\s]+([0-9a-f]{64})"_q,
		QRegularExpression::CaseInsensitiveOption
	).match(object.value(u"body"_q).toString());
	if (hash.hasMatch()) {
		result.sha256 = QByteArray::fromHex(hash.captured(1).toLatin1());
	}
	for (const auto &value : object.value(u"assets"_q).toArray()) {
		const auto asset = value.toObject();
		const auto name = asset.value(u"name"_q).toString();
		const auto url = asset.value(u"browser_download_url"_q).toString();
		if (name.endsWith(u".exe"_q, Qt::CaseInsensitive)
			&& url.startsWith(DownloadPrefix())) {
			result.url = url;
			result.size = qint64(asset.value(u"size"_q).toDouble());
			break;
		}
	}
	return result;
}

class Updater final : public QObject {
public:
	explicit Updater(QObject *parent);

	[[nodiscard]] rpl::producer<State> value() const;

	void start();
	void enabledChanged();
	void check(bool manual);
	void install();

private:
	[[nodiscard]] bool canInstall() const;
	void cleanup();
	void checkDone(QNetworkReply *reply, bool manual);
	void downloadDone(QNetworkReply *reply);
	void failDownload();
	bool replaceExecutable();

	QNetworkAccessManager _manager;
	rpl::variable<State> _state;
	Release _release;
	QPointer<QNetworkReply> _checking;
	QPointer<QNetworkReply> _downloading;
	std::unique_ptr<QFile> _file;
	std::unique_ptr<QCryptographicHash> _hash;
	base::Timer _timer;

};

Updater::Updater(QObject *parent)
: QObject(parent)
, _timer([=] { check(false); }) {
}

rpl::producer<State> Updater::value() const {
	return _state.value();
}

bool Updater::canInstall() const {
	return Platform::IsWindows()
		&& (MarsgramCurrentBuild() > 0)
		&& !cExeName().isEmpty();
}

void Updater::cleanup() {
	if (!Platform::IsWindows() || cExeName().isEmpty()) {
		return;
	}
	QFile::remove(ExecutablePath() + u".old"_q);
	if (!_file) {
		QFile::remove(ExecutablePath() + u".new"_q);
	}
}

void Updater::start() {
	cleanup();
	enabledChanged();
}

void Updater::enabledChanged() {
	if (canInstall() && cAutoUpdate()) {
		if (!_timer.isActive()) {
			_timer.callOnce(kFirstCheckDelay);
		}
	} else {
		_timer.cancel();
	}
}

void Updater::check(bool manual) {
	cleanup();
	if (_checking || _downloading) {
		return;
	} else if (!manual && (!canInstall() || !cAutoUpdate())) {
		return;
	}
	if (manual) {
		_state = State{ .type = State::Type::Checking };
	}
	const auto reply = _manager.get(PrepareRequest(LatestReleaseUrl()));
	_checking = reply;
	connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
		if (_checking == reply) {
			_checking = nullptr;
			checkDone(reply, manual);
		}
	});
}

void Updater::checkDone(QNetworkReply *reply, bool manual) {
	const auto failed = (reply->error() != QNetworkReply::NoError);
	const auto release = failed
		? Release()
		: ParseRelease(reply->read(kMaxInfoSize));
	const auto good = (release.build > 0)
		&& !release.url.isEmpty()
		&& (release.size > 0)
		&& !release.sha256.isEmpty();
	if (good && release.build > MarsgramCurrentBuild()) {
		_release = release;
		_state = State{
			.type = State::Type::Available,
			.build = release.build,
			.canInstall = canInstall(),
		};
	} else if (good) {
		_state = State{ .type = State::Type::Latest };
	} else if (manual) {
		_state = State{ .type = State::Type::Failed };
	}
	if (canInstall() && cAutoUpdate()) {
		_timer.callOnce(good ? kCheckInterval : kRetryInterval);
	}
}

void Updater::install() {
	const auto state = _state.current();
	if (state.type != State::Type::Available
		|| !state.canInstall
		|| _downloading) {
		return;
	}
	_file = std::make_unique<QFile>(ExecutablePath() + u".new"_q);
	if (!_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		failDownload();
		return;
	}
	_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
	_state = State{
		.type = State::Type::Downloading,
		.build = _release.build,
	};
	const auto reply = _manager.get(PrepareRequest(_release.url));
	_downloading = reply;
	connect(reply, &QNetworkReply::readyRead, this, [=] {
		if (_downloading != reply || !_file) {
			return;
		}
		const auto bytes = reply->readAll();
		_hash->addData(bytes);
		if (_file->write(bytes) != bytes.size()
			|| _file->size() > _release.size) {
			reply->abort();
		}
	});
	connect(reply, &QNetworkReply::downloadProgress, this, [=](
			qint64 received,
			qint64) {
		if (_downloading != reply || _release.size <= 0) {
			return;
		}
		auto state = _state.current();
		state.percent = int(std::clamp(
			(received * 100) / _release.size,
			qint64(0),
			qint64(100)));
		_state = state;
	});
	connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
		if (_downloading == reply) {
			_downloading = nullptr;
			downloadDone(reply);
		}
	});
}

void Updater::downloadDone(QNetworkReply *reply) {
	if (!_file) {
		return;
	}
	const auto bytes = reply->readAll();
	_hash->addData(bytes);
	const auto written = (_file->write(bytes) == bytes.size())
		&& _file->flush();
	const auto size = _file->size();
	_file->close();
	const auto good = written
		&& (reply->error() == QNetworkReply::NoError)
		&& (size == _release.size)
		&& (_hash->result() == _release.sha256);
	if (!good || !replaceExecutable()) {
		failDownload();
		return;
	}
	_file = nullptr;
	_hash = nullptr;
	cSetRestarting(true);
	Quit();
}

// A running executable can't be overwritten or deleted on Windows, but it
// can be renamed. So the current one is renamed to ".old", the downloaded
// one takes its place and the ".old" file is removed on the next launch.
// If the second rename fails, the first one is rolled back.
bool Updater::replaceExecutable() {
	const auto path = ExecutablePath();
	const auto fresh = path + u".new"_q;
	const auto old = path + u".old"_q;
	QFile::remove(old);
	if (QFile::exists(old) || !Rename(path, old)) {
		return false;
	} else if (!Rename(fresh, path)) {
		if (!Rename(old, path)) {
			LOG(("Marsgram Update Error: "
				"Could not restore the executable from \"%1\"."
				).arg(old));
		}
		return false;
	}
	return true;
}

void Updater::failDownload() {
	if (_file) {
		_file->close();
		_file->remove();
	}
	_file = nullptr;
	_hash = nullptr;
	_state = State{ .type = State::Type::Failed };
}

[[nodiscard]] Updater *Instance() {
	if (Platform::IsWindowsStoreBuild()) {
		return nullptr;
	}
	static auto result = QPointer<Updater>();
	if (!result) {
		result = new Updater(&App());
	}
	return result.data();
}

} // namespace

int MarsgramCurrentBuild() {
	return MARSGRAM_BUILD_NUMBER;
}

rpl::producer<MarsgramUpdateState> MarsgramUpdateStateValue() {
	if (const auto updater = Instance()) {
		return updater->value();
	}
	return rpl::single(MarsgramUpdateState());
}

void MarsgramUpdaterStart() {
	if (const auto updater = Instance()) {
		updater->start();
	}
}

void MarsgramUpdaterEnabledChanged() {
	if (const auto updater = Instance()) {
		updater->enabledChanged();
	}
}

void MarsgramUpdaterCheck() {
	if (const auto updater = Instance()) {
		updater->check(true);
	}
}

void MarsgramUpdaterInstall() {
	if (const auto updater = Instance()) {
		updater->install();
	}
}

} // namespace Core
