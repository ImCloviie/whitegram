// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_wrapped/chat_wrapped_loader.h"

#include "apiwrap.h"
#include "base/unixtime.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "main/main_session.h"

#include <QtCore/QDateTime>

namespace WhiteFeatures::ChatWrapped {
namespace {

constexpr auto kPerRequest = 100;

[[nodiscard]] int UtcOffset() {
	// shortcut: one offset for the whole history, DST is not applied.
	return QDateTime::currentDateTime().offsetFromUtc();
}

[[nodiscard]] int FloodSeconds(const QString &type) {
	if (!type.startsWith(u"FLOOD_WAIT_"_q)
		&& !type.startsWith(u"FLOOD_PREMIUM_WAIT_"_q)) {
		return 0;
	}
	return std::max(type.mid(type.lastIndexOf('_') + 1).toInt(), 1);
}

[[nodiscard]] Kind DocumentKind(
		const MTPDmessageMediaDocument &media,
		Message &message) {
	const auto document = media.vdocument();
	if (!document || document->type() != mtpc_document) {
		return Kind::File;
	}
	const auto &fields = document->c_document();
	auto sticker = false;
	auto round = media.is_round();
	auto voice = media.is_voice();
	auto video = media.is_video();
	auto animated = false;
	for (const auto &attribute : fields.vattributes().v) {
		attribute.match([&](
				const MTPDdocumentAttributeSticker &data) {
			sticker = true;
			message.sticker = quint64(fields.vid().v);
			message.stickerEmoji = qs(data.valt());
		}, [&](const MTPDdocumentAttributeAudio &data) {
			voice = voice || data.is_voice();
		}, [&](const MTPDdocumentAttributeVideo &data) {
			round = round || data.is_round_message();
			video = true;
		}, [&](const MTPDdocumentAttributeAnimated &) {
			animated = true;
		}, [](const auto &) {
		});
	}
	return sticker
		? Kind::Sticker
		: round
		? Kind::Round
		: voice
		? Kind::Voice
		: animated
		? Kind::Gif
		: video
		? Kind::Video
		: Kind::File;
}

[[nodiscard]] Kind MediaKind(const MTPMessageMedia &media, Message &message) {
	return media.match([](const MTPDmessageMediaPhoto &) {
		return Kind::Photo;
	}, [&](const MTPDmessageMediaDocument &data) {
		return DocumentKind(data, message);
	}, [](const MTPDmessageMediaWebPage &) {
		return Kind::Text;
	}, [](const MTPDmessageMediaEmpty &) {
		return Kind::Text;
	}, [](const auto &) { return Kind::Other; });
}

} // namespace

bool Available(not_null<PeerData*> peer) {
	if (peer->isUser()) {
		return !peer->isSelf()
			&& !peer->isRepliesChat()
			&& !peer->isVerifyCodes();
	}
	return peer->isChat()
		|| (peer->isMegagroup() && !peer->isMonoforum());
}

Loader::Loader(
	not_null<PeerData*> peer,
	TimeId since,
	Fn<void(Progress)> progress,
	Fn<void(Loaded)> done,
	Fn<void(QString)> failed)
: _session(&peer->session())
, _alive(base::make_weak(_session.get()))
, _since(since)
, _progress(std::move(progress))
, _done(std::move(done))
, _failed(std::move(failed))
, _peers({ peer })
, _collector(UtcOffset())
, _waitTimer([=] {
	_tickTimer.cancel();
	_waitTill = 0;
	request();
})
, _tickTimer([=] { report(); }) {
	if (const auto chat = peer->migrateFrom()) {
		_peers.push_back(chat);
	}
	requestStart();
}

Loader::~Loader() {
	if (_requestId && _alive) {
		_session->api().request(_requestId).cancel();
	}
}

// The oldest message: the cover counts days from it, not from the period.
void Loader::requestStart() {
	_requestId = _session->api().request(MTPmessages_GetHistory(
		_peers.back()->input(),
		MTP_int(1), // offset_id
		MTP_int(0), // offset_date
		MTP_int(-1), // add_offset
		MTP_int(1), // limit
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		_requestId = 0;
		auto start = qint64();
		result.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			for (const auto &message : data.vmessages().v) {
				message.match([](const MTPDmessageEmpty &) {
				}, [&](const auto &fields) {
					const auto date = qint64(
						fields.vdate().v);
					if (date > 0
						&& (!start || date < start)) {
						start = date;
					}
				});
			}
		});
		_collector.setStart(start);
		request();
	}).fail([=] {
		_requestId = 0;
		request();
	}).send();
}

void Loader::request() {
	if (!_alive) {
		return;
	}
	_requestId = _session->api().request(MTPmessages_GetHistory(
		_peers.front()->input(),
		MTP_int(_offset.bare), // offset_id
		MTP_int(0), // offset_date
		MTP_int(0), // add_offset
		MTP_int(kPerRequest), // limit
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		_requestId = 0;
		apply(result);
	}).fail([=](const MTP::Error &error) {
		_requestId = 0;
		if (const auto seconds = FloodSeconds(error.type())) {
			_waitTill = crl::now() + seconds * crl::time(1000);
			_waitTimer.callOnce(seconds * crl::time(1000));
			_tickTimer.callEach(1000);
			report();
		} else if (_collector.count() > 0) {
			// The counted part beats nothing after a long load.
			_truncated = true;
			finish();
		} else {
			_failed(error.type());
		}
	}).handleFloodErrors().send();
}

void Loader::apply(const MTPmessages_Messages &result) {
	const auto first = !_offset;
	const QVector<MTPMessage> *list = nullptr;
	auto count = 0;
	result.match([](const MTPDmessages_messagesNotModified &) {
	}, [&](const auto &data) {
		_session->data().processUsers(data.vusers());
		_session->data().processChats(data.vchats());
		list = &data.vmessages().v;
		if constexpr (requires { data.vcount(); }) {
			count = data.vcount().v;
		} else {
			count = int(list->size());
		}
	});
	if (!list || list->isEmpty()) {
		next();
		return;
	}
	if (first) {
		_total += count;
	}
	const auto was = _offset;
	auto stop = false;
	for (const auto &message : *list) {
		const auto id = message.match([](const auto &data) {
			return data.vid().v;
		});
		if (id > 0 && (!_offset || id < _offset.bare)) {
			_offset = MsgId(id);
		}
		message.match([](const MTPDmessageEmpty &) {
		}, [&](const MTPDmessageService &data) {
			if (data.vdate().v < _since) {
				stop = true;
			}
		}, [&](const MTPDmessage &data) {
			if (stop || data.vdate().v < _since) {
				stop = true;
				return;
			}
			add(data);
			_reached = data.vdate().v;
			if (_collector.count() >= kMessagesLimit) {
				_truncated = true;
				stop = true;
			}
		});
		if (stop) {
			break;
		}
	}
	report();
	if (stop) {
		finish();
	} else if (was && _offset >= was) {
		next();
	} else {
		request();
	}
}

void Loader::add(const MTPDmessage &data) {
	auto message = Message();
	message.date = data.vdate().v;
	const auto author = data.is_out()
		? _session->userPeerId()
		: data.vfrom_id()
		? peerFromMTP(*data.vfrom_id())
		: peerFromMTP(data.vpeer_id());
	message.author = author.value;
	message.text = qs(data.vmessage());
	if (const auto media = data.vmedia()) {
		message.kind = MediaKind(*media, message);
	}
	_collector.add(message);
}

void Loader::next() {
	_peers.erase(_peers.begin());
	_offset = 0;
	if (_peers.empty()) {
		finish();
	} else {
		request();
	}
}

void Loader::finish() {
	_tickTimer.cancel();
	_waitTimer.cancel();
	_done({
		.stats = _collector.finish(base::unixtime::now()),
		.truncated = _truncated,
	});
}

void Loader::report() {
	const auto left = _waitTill ? (_waitTill - crl::now()) : crl::time();
	_progress({
		.loaded = _collector.count(),
		.total = _total,
		.reached = (_reached
			? base::unixtime::parse(_reached).date()
			: QDate()),
		.wait = int(std::max(left + 999, crl::time()) / 1000),
	});
}

} // namespace WhiteFeatures::ChatWrapped
