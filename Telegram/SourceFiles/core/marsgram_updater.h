/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Core {

struct MarsgramUpdateState {
	enum class Type : uchar {
		None,
		Checking,
		Latest,
		Available,
		Downloading,
		Failed,
	};
	Type type = Type::None;
	int build = 0;
	int percent = 0;
	bool canInstall = false;

	friend bool operator==(
		const MarsgramUpdateState &,
		const MarsgramUpdateState &) = default;
};

[[nodiscard]] int MarsgramCurrentBuild();
[[nodiscard]] rpl::producer<MarsgramUpdateState> MarsgramUpdateStateValue();

void MarsgramUpdaterStart();
void MarsgramUpdaterEnabledChanged();
void MarsgramUpdaterCheck();
void MarsgramUpdaterInstall();

} // namespace Core
