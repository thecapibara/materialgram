/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "core/privacy_confirm.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_peer.h"
#include "data/data_user.h"
#include "history/history.h"
#include "boxes/abstract_box.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/box_content.h"
#include "ui/layers/layer_widget.h"

#include <QtCore/QDateTime>

namespace Core::Privacy {

bool IsRiskyChat(not_null<History*> history) {
	const auto peer = history->peer;
	if (peer->isSelf() || peer->isBot()) {
		return false;
	}
	// First ever message in this chat.
	if (history->lastMessageKnown() && !history->lastMessage()) {
		return true;
	}
	// Private chat with someone who is not in the contacts.
	if (const auto user = peer->asUser()) {
		if (!user->isSelf() && !user->isBot() && !user->isContact()) {
			return true;
		}
	}
	return false;
}

bool SendConfirmation::check(
		not_null<History*> history,
		Fn<void()> proceed) {
	if (!Core::App().settings().confirmRiskySends()
		|| !IsRiskyChat(history)) {
		return true;
	}
	const auto now = QDateTime::currentMSecsSinceEpoch();
	if (_confirmed.get() == history.get() && now < _confirmedUntil) {
		return true;
	}

	const auto weak = base::make_weak(history);
	const auto name = history->peer->name();
	Ui::show(Ui::MakeConfirmBox({
		.text = u"Send to \"%1\"?\nThis chat is not in your contacts."_q
			.arg(name),
		.confirmed = [=](Fn<void()> close) {
			close();
			if (const auto strong = weak.get()) {
				_confirmed = strong;
				_confirmedUntil = QDateTime::currentMSecsSinceEpoch()
					+ 15000;
				proceed();
			}
		},
		.confirmText = u"Send"_q,
	}), Ui::LayerOption::KeepOther);
	return false;
}

} // namespace Core::Privacy
