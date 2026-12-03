// This file is part of Whitegram for Desktop.
#include "white/features/live_transcribe/live_transcribe_bubble.h"

#include "ayu/ayu_ui_settings.h"
#include "styles/style_basic.h"
#include "styles/style_chat_helpers.h"
#include "ui/effects/animation_value.h"
#include "white/features/live_transcribe/live_transcribe.h"
#include "white/white_settings.h"

#include <QtGui/QGlyphRun>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QRawFont>

namespace WhiteFeatures::LiveTranscribe {
namespace {

constexpr auto kMaxLines = 4;
constexpr auto kCardMaxLines = 6;
constexpr auto kLetterStagger = crl::time(14);
constexpr auto kMaxStagger = crl::time(420);
constexpr auto kTelegramDuration = crl::time(700);
constexpr auto kShowDuration = crl::time(180);
constexpr auto kPendingOpacity = 0.55;

using Mode = AyuUiSettings::TypingAnimation;
using Frame = AyuUiSettings::TypingAnimationFrame;

// 0 in the settings is the Telegram-like look: Off here.
[[nodiscard]] Mode CurrentMode() {
	return Mode(WhiteSettings::getInstance().liveTranscribeAnimation());
}

[[nodiscard]] crl::time Duration(Mode mode) {
	return (mode == Mode::Off)
		? kTelegramDuration
		: AyuUiSettings::TypingAnimationDuration(mode);
}

// Telegram: the new word glows in the accent color and cools down to the text color.
[[nodiscard]] Frame ComputeFrame(Mode mode, double progress) {
	if (mode != Mode::Off) {
		return AyuUiSettings::ComputeTypingAnimationFrame(mode, progress);
	}
	const auto t = std::clamp(progress, 0., 1.);
	auto result = Frame();
	result.opacity = std::min(1., t * 4.);
	result.accent = (1. - t) * (1. - t);
	return result;
}

} // namespace

Bubble::Bubble(not_null<Ui::RpWidget*> parent)
: RpWidget(parent) {
	setCursor(style::cur_pointer);
	_animation.init([=](crl::time now) {
		update();
		return (now < _animateTill);
	});
	hide();
}

void Bubble::setAnchor(QRect bar) {
	_anchor = bar;
	relayout();
}

void Bubble::setText(const Text &text) {
	auto full = text.committed;
	if (!full.isEmpty() && !text.pending.isEmpty()) {
		full.append(QChar(' '));
	}
	full.append(text.pending);
	if (_text == full && _committed == int(text.committed.size())) {
		return;
	}
	auto prefix = 0;
	const auto size = int(full.size());
	const auto common = std::min(int(_text.size()), size);
	while (prefix < common && _text[prefix] == full[prefix]) {
		++prefix;
	}
	const auto now = crl::now();
	const auto duration = Duration(CurrentMode());
	_born.resize(prefix);
	_born.reserve(size);
	for (auto i = prefix; i != size; ++i) {
		const auto delay = std::min(
			crl::time(i - prefix) * kLetterStagger,
			kMaxStagger);
		_born.push_back(now + delay);
	}
	if (prefix != size) {
		_animateTill = std::max(_animateTill, _born.back() + duration);
		if (!_animation.animating()) {
			_animation.start();
		}
	}
	const auto appeared = _text.isEmpty() && !full.isEmpty();
	_text = full;
	_committed = int(text.committed.size());
	relayout();
	if (appeared) {
		_showAnimation.start([=] { update(); }, 0., 1., kShowDuration);
	}
	update();
}

void Bubble::clear() {
	_text = QString();
	_committed = 0;
	_born.clear();
	_animation.stop();
	_showAnimation.stop();
	hide();
}

void Bubble::relayout() {
	const auto padding = st::normalFont->height / 2;
	const auto margin = padding;
	// The column above the send button stays free for lock, pause and view-once.
	const auto available = _anchor.width()
		- 2 * margin
		- st::historySendSize.width();
	const auto shape = WhiteSettings::getInstance().liveTranscribeShape();
	const auto card = (shape != 0);
	auto width = card
		? std::min(available, st::normalFont->height * 13)
		: available;
	const auto maxLines = std::min(
		card ? kCardMaxLines : kMaxLines,
		int((_anchor.y() - 2 * margin - 2 * padding) / st::normalFont->height));
	if (_text.isEmpty() || width <= 4 * padding || maxLines < 1) {
		hide();
		return;
	}
	_layout.setText(_text);
	_layout.setFont(st::normalFont->f);
	auto option = _layout.textOption();
	option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	_layout.setTextOption(option);
	_layout.beginLayout();
	auto y = 0.;
	_lineHeight = st::normalFont->height;
	while (true) {
		auto line = _layout.createLine();
		if (!line.isValid()) {
			break;
		}
		line.setLineWidth(width - 2 * padding);
		line.setPosition(QPointF(0., y));
		y += _lineHeight;
	}
	_layout.endLayout();
	const auto lines = _layout.lineCount();
	const auto visible = std::min(lines, maxLines);
	_scroll = (lines - visible) * _lineHeight;
	const auto height = 2 * padding + visible * _lineHeight;
	if (card) {
		// The card is as wide as its longest line.
		auto natural = 0.;
		for (auto i = 0; i != lines; ++i) {
			natural = std::max(natural, _layout.lineAt(i).naturalTextWidth());
		}
		width = std::min(width, int(std::ceil(natural)) + 2 * padding);
	}
	setGeometry(
		(shape == 1)
			? (_anchor.x() + margin + available - width)
			: (_anchor.x() + margin),
		_anchor.y() - margin - height,
		width,
		height);
	show();
	raise();
}

void Bubble::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);

	const auto shown = _showAnimation.value(1.);
	p.setOpacity(shown);
	p.translate(0., (1. - shown) * _lineHeight / 2.);

	const auto padding = st::normalFont->height / 2;
	const auto radius = float64(st::roundRadiusLarge) * 2.;
	p.setPen(st::shadowFg);
	p.setBrush(st::historyComposeAreaBg);
	p.drawRoundedRect(
		QRectF(rect()).marginsRemoved(QMarginsF(0.5, 0.5, 0.5, 0.5)),
		radius,
		radius);

	p.setClipRect(rect().marginsRemoved(QMargins(0, padding, 0, padding)));
	const auto origin = QPointF(padding, padding - _scroll);
	const auto mode = CurrentMode();
	const auto duration = Duration(mode);
	const auto now = crl::now();
	const auto accent = st::windowActiveTextFg->c;
	const auto colorFor = [&](int index) {
		auto result = st::historyComposeAreaFg->c;
		if (index >= _committed) {
			result.setAlphaF(result.alphaF() * kPendingOpacity);
		}
		return result;
	};
	const auto settled = [&](int index) {
		return (now - _born[index]) >= duration;
	};
	for (auto i = 0, count = _layout.lineCount(); i != count; ++i) {
		const auto line = _layout.lineAt(i);
		const auto top = origin.y() + line.y();
		if (top + _lineHeight <= 0 || top >= height()) {
			continue;
		}
		const auto from = line.textStart();
		const auto till = from + line.textLength();
		for (auto at = from; at < till;) {
			if (settled(at)) {
				// A run of letters that no longer move, in one color.
				auto end = at + 1;
				while (end < till
					&& settled(end)
					&& ((end < _committed) == (at < _committed))) {
					++end;
				}
				p.setPen(colorFor(at));
				for (const auto &run : line.glyphRuns(at, end - at)) {
					p.drawGlyphRun(origin, run);
				}
				at = end;
				continue;
			}
			const auto progress = float64(now - _born[at]) / duration;
			const auto frame = ComputeFrame(mode, progress);
			auto runs = line.glyphRuns(at, 1);
			if (frame.opacity > 0. && !runs.isEmpty() && !_text[at].isSpace()) {
				const auto x1 = line.cursorToX(at);
				const auto x2 = line.cursorToX(at + 1);
				const auto rect = QRectF(
					origin.x() + std::min(x1, x2),
					top,
					std::abs(x2 - x1),
					_lineHeight);
				if (frame.scramble && !runs.front().positions().isEmpty()) {
					auto &run = runs.front();
					const auto raw = run.rawFont();
					const auto glyphs = raw.glyphIndexesForString(QString(
						AyuUiSettings::TypingScrambleChar(at * 31, progress)));
					if (!glyphs.isEmpty() && glyphs.front()) {
						run.setGlyphIndexes({ glyphs.front() });
						run.setPositions({ run.positions().front() });
					}
				}
				p.save();
				p.setOpacity(shown * frame.opacity);
				const auto center = rect.center();
				p.translate(center + QPointF(0., frame.offsetY * rect.height()));
				p.scale(frame.scale, frame.scale);
				p.translate(-center);
				if (frame.split > 0.) {
					const auto dx = frame.split * rect.height();
					p.setOpacity(shown * frame.opacity * 0.6);
					p.setPen(QColor(0, 229, 255));
					p.drawGlyphRun(origin + QPointF(-dx, 0.), runs.front());
					p.setPen(QColor(255, 0, 170));
					p.drawGlyphRun(origin + QPointF(dx, 0.), runs.front());
					p.setOpacity(shown * frame.opacity);
				}
				p.setPen(anim::color(colorFor(at), accent, frame.accent));
				for (const auto &run : runs) {
					p.drawGlyphRun(origin, run);
				}
				p.restore();
			}
			++at;
		}
	}
}

void Bubble::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton && rect().contains(e->pos())) {
		_clicks.fire({});
	}
}

} // namespace WhiteFeatures::LiveTranscribe
