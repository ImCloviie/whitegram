// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_painter.h"

#include "white/features/eye_background/eye_violet.h"

#include <QtCore/QDateTime>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontMetricsF>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainterPath>
#include <QtGui/QRadialGradient>
#include <QtGui/QTextLayout>

namespace WhiteFeatures::ChatReplay {
namespace {

using EyeBackground::Violet;

constexpr auto kWidth = 1080.f;
constexpr auto kSide = 48.f;
constexpr auto kTextWidth = 680.f;
constexpr auto kPadX = 34.f;
constexpr auto kPadY = 22.f;
constexpr auto kLine = 56.f;
constexpr auto kRadius = 38.f;
constexpr auto kTail = 10.f;
constexpr auto kSpace = 18.f;
constexpr auto kAuthor = 44.f;
constexpr auto kMetaLine = 34.f;
constexpr auto kMediaWidth = 560.f;
constexpr auto kMediaHeight = 420.f;
constexpr auto kTypingWidth = 150.f;
constexpr auto kTypingHeight = 84.f;
constexpr auto kChip = 64.f;
constexpr auto kHeaderTop = 70.f;
constexpr auto kHeaderHeight = 160.f;
constexpr auto kFooter = 210.f;
constexpr auto kEyeTick = crl::time(16);
constexpr auto kGlyphSize = 18.f;
constexpr auto kEyeOpacity = 0.85;

constexpr auto kBackground = QRgb(0xFF09080E);
constexpr auto kViolet = QRgb(0xFF9666FF);
constexpr auto kLilac = QRgb(0xFFC478FF);
constexpr auto kIncoming = QRgb(0xFF1B1924);
constexpr auto kText = QRgb(0xFFEEECF5);
constexpr auto kDim = QRgb(0xFF9692A8);
constexpr auto kRed = QRgb(0xFFFF5470);
constexpr auto kAuthors = std::array<QRgb, 6>{
	0xFFFF8A9A,
	0xFF7FD3FF,
	0xFFFFC46B,
	0xFF8BE39A,
	0xFFC9A0FF,
	0xFFFF9ED8,
};

[[nodiscard]] QColor Color(QRgb rgb, float alpha = 1.f) {
	auto result = QColor::fromRgba(rgb);
	result.setAlphaF(std::clamp(alpha, 0.f, 1.f));
	return result;
}

[[nodiscard]] float EaseOut(float x) {
	const auto left = 1.f - std::clamp(x, 0.f, 1.f);
	return 1.f - left * left * left;
}

[[nodiscard]] float EaseBack(float x) {
	constexpr auto kOver = 1.4f;
	const auto t = std::clamp(x, 0.f, 1.f) - 1.f;
	return t * t * ((kOver + 1.f) * t + kOver) + 1.f;
}

[[nodiscard]] float Mix(float a, float b, float k) {
	return a + (b - a) * k;
}

[[nodiscard]] QFont MakeFont(const QString &family, float size, int weight) {
	auto result = QFont(family);
	result.setPixelSize(int(size));
	result.setWeight(QFont::Weight(weight));
	result.setHintingPreference(QFont::PreferNoHinting);
	return result;
}

[[nodiscard]] QImage Blur(const QImage &image, int factor) {
	if (image.isNull()) {
		return image;
	}
	const auto size = image.size();
	return image.scaled(
		std::max(size.width() / factor, 1),
		std::max(size.height() / factor, 1),
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation
	).scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

[[nodiscard]] QPainterPath BubblePath(QRectF rect, bool out) {
	const auto big = std::min(kRadius, float(rect.height() / 2.));
	const auto small = std::min(kTail, big);
	const auto right = out ? small : big;
	const auto left = out ? big : small;
	const auto arc = [](QPointF corner, float radius) {
		return QRectF(corner, QSizeF(radius * 2., radius * 2.));
	};
	auto result = QPainterPath();
	result.moveTo(rect.left() + big, rect.top());
	result.lineTo(rect.right() - big, rect.top());
	const auto r = rect.right();
	const auto b = rect.bottom();
	result.arcTo(arc({ r - big * 2., rect.top() }, big), 90, -90);
	result.lineTo(r, b - right);
	result.arcTo(arc({ r - right * 2., b - right * 2. }, right), 0, -90);
	result.lineTo(rect.left() + left, b);
	result.arcTo(arc({ rect.left(), b - left * 2. }, left), 270, -90);
	result.lineTo(rect.left(), rect.top() + big);
	result.arcTo(arc(rect.topLeft(), big), 180, -90);
	result.closeSubpath();
	return result;
}

[[nodiscard]] QString TimeText(crl::time at) {
	return QDateTime::fromMSecsSinceEpoch(at).toString(
		QStringLiteral("HH:mm"));
}

struct EyeInput {
	QPointF look;
	float pulse = 0.f;
	bool blink = false;
};

[[nodiscard]] EyeInput InputAt(
		const Timeline &timeline,
		const std::vector<Message> &messages,
		crl::time now) {
	auto result = EyeInput{ .look = QPointF(0., 0.6) };
	for (const auto &event : timeline.events) {
		if (event.at > now) {
			break;
		}
		const auto part = event.duration
			? float(now - event.at) / event.duration
			: 1.f;
		const auto active = (part < 1.f);
		const auto shows = (event.kind == Kind::Typing)
			|| (event.kind == Kind::Appear);
		if (shows) {
			const auto out = messages[event.message].out;
			result.look = QPointF(out ? 0.7 : -0.7, 1.);
		}
		if (event.kind == Kind::Appear && active) {
			result.pulse = 1.f - part;
		} else if (event.kind == Kind::Edit && active) {
			result.pulse = 0.5f * (1.f - part);
		} else if (event.kind == Kind::Delete) {
			result.blink = (now - event.at < kEyeTick);
		}
	}
	return result;
}

} // namespace

Painter::Painter(std::vector<Message> messages, Look look)
: _messages(std::move(messages))
, _look(std::move(look))
, _timeline(Build(_messages, _look.history))
, _text(MakeFont(_look.font, 42.f, 400))
, _small(MakeFont(_look.font, 26.f, 400))
, _tag(MakeFont(_look.font, 24.f, 600))
, _name(MakeFont(_look.font, 44.f, 600)) {
	_mark = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	_mark.setPixelSize(30);
	_mark.setBold(true);
}

Painter::~Painter() = default;

crl::time Painter::duration() const {
	return _timeline.duration;
}

Painter::Wrapped Painter::wrap(const QFont &font, const QString &text) const {
	auto result = Wrapped();
	auto copy = text;
	copy.replace(QChar('\n'), QChar::LineSeparator);
	auto layout = QTextLayout(copy, font);
	auto option = QTextOption();
	option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	layout.setTextOption(option);
	layout.beginLayout();
	while (true) {
		auto line = layout.createLine();
		if (!line.isValid()) {
			break;
		}
		line.setLineWidth(kTextWidth);
		const auto width = float(line.naturalTextWidth());
		const auto start = line.textStart();
		const auto text = copy.mid(start, line.textLength());
		result.lines.push_back(text.trimmed());
		result.widths.push_back(width);
		result.width = std::max(result.width, width);
	}
	layout.endLayout();
	if (result.lines.empty()) {
		result.lines.push_back(QString());
		result.widths.push_back(0.f);
	}
	return result;
}

QString Painter::author(const Message &message) const {
	if (!_look.group || message.out) {
		return QString();
	}
	return (_look.hideNames && _look.member)
		? _look.member(message.authorIndex)
		: message.author;
}

const Painter::Shape &Painter::shape(int message, int revision) {
	const auto key = std::make_pair(message, revision);
	if (const auto i = _shapes.find(key); i != end(_shapes)) {
		return i->second;
	}
	const auto &data = _messages[message];
	auto result = Shape();
	result.text = wrap(_text, data.texts[revision].text);
	result.author = author(data);
	if (!data.thumbnail.isNull()) {
		const auto width = float(data.thumbnail.width());
		const auto height = float(data.thumbnail.height());
		const auto k = std::min(
			kMediaWidth / width,
			kMediaHeight / height);
		result.media = QSizeF(std::max(width * k, 240.f), height * k);
	}
	const auto tag = !_look.history
		? QString()
		: data.deleted
		? _look.deleted
		: (data.texts.size() > 1)
		? _look.edited
		: QString();
	auto meta = float(
		QFontMetricsF(_small).horizontalAdvance(TimeText(data.sent)));
	if (!tag.isEmpty()) {
		const auto metrics = QFontMetricsF(_tag);
		meta += float(metrics.horizontalAdvance(tag)) + 14.f;
	}
	const auto last = result.text.widths.back() + meta + 20.f;
	result.metaLine = (last > kTextWidth);
	const auto authorWidth = result.author.isEmpty()
		? 0.f
		: float(QFontMetricsF(_tag).horizontalAdvance(result.author));
	const auto width = std::max({
		result.text.width,
		result.metaLine ? meta : last,
		float(result.media.width()),
		authorWidth,
		60.f,
	});
	const auto media = result.media.isEmpty()
		? 0.f
		: (float(result.media.height()) + 14.f);
	result.textTop = kPadY
		+ (result.author.isEmpty() ? 0.f : kAuthor)
		+ media;
	const auto lines = float(result.text.lines.size());
	result.size = QSizeF(
		width + kPadX * 2.f,
		result.textTop
			+ lines * kLine
			+ (result.metaLine ? kMetaLine : 0.f)
			+ kPadY);
	return _shapes.emplace(key, std::move(result)).first->second;
}

float Painter::height(const Item &item) {
	const auto appear = EaseOut(item.appear);
	if (item.message < 0) {
		return (kChip + 26.f) * appear;
	}
	const auto &now = shape(item.message, item.revision);
	auto result = float(now.size.height());
	if (item.edit >= 0.f && item.edit < 1.f && item.revision > 0) {
		const auto &was = shape(item.message, item.revision - 1);
		const auto from = float(was.size.height());
		result = Mix(from, result, EaseOut(item.edit));
	}
	return (result + kSpace) * appear;
}

void Painter::paint(QImage &target, crl::time now) {
	const auto scale = float(target.width()) / kWidth;
	const auto frame = target.height() / scale;
	if (scale != _scale || frame != _frameHeight) {
		_scale = scale;
		_frameHeight = frame;
		_violet = nullptr;
		_atlas = QImage();
	}
	const auto state = StateAt(_timeline, now);
	target.fill(QColor::fromRgba(kBackground));

	auto p = QPainter(&target);
	p.setRenderHints(QPainter::Antialiasing
		| QPainter::TextAntialiasing
		| QPainter::SmoothPixmapTransform);
	paintEye(p, now);
	p.scale(scale, scale);

	const auto eyeHeight = std::min(frame, kWidth * 1.42f);
	auto vignette = QRadialGradient(
		QPointF(kWidth / 2., eyeHeight / 2.),
		std::max(kWidth, eyeHeight) * 0.62);
	vignette.setColorAt(0.45, Color(kBackground, 0.f));
	vignette.setColorAt(1., Color(kBackground, 0.8f));
	p.fillRect(QRectF(0., 0., kWidth, frame), vignette);

	const auto bottom = frame - kFooter;
	auto heights = std::vector<float>();
	auto total = 0.f;
	for (const auto &item : state.items) {
		heights.push_back(this->height(item));
		total += heights.back();
	}
	const auto typing = (state.typing >= 0)
		? EaseOut(std::min(state.typingProgress * 5.f, 1.f))
		: 0.f;
	total += typing * (kTypingHeight + kSpace);
	auto top = bottom - total;
	for (auto i = 0; i != int(state.items.size()); ++i) {
		const auto &item = state.items[i];
		if (top + heights[i] > 0.f) {
			const auto shown = (top + heights[i]) / 200.f;
			p.setOpacity(std::clamp(shown, 0.f, 1.f));
			if (item.message >= 0) {
				paintBubble(p, item, top);
			} else {
				paintChip(p, target, item, top);
			}
		}
		top += heights[i];
	}
	p.setOpacity(1.);
	if (state.typing >= 0) {
		paintTyping(p, state.typing, state.typingProgress, top);
	}
	paintHeader(p, target, state);
	paintFooter(p, state, frame);
}

void Painter::advanceEye(crl::time now) {
	if (_violet && now >= _eyeAt) {
		while (_eyeAt + kEyeTick <= now) {
			_eyeAt += kEyeTick;
			const auto input = InputAt(
				_timeline,
				_messages,
				_eyeAt);
			[[maybe_unused]] const auto moved = _violet->advance({
				.now = _eyeAt,
				.dt = kEyeTick / 1000.f,
				.look = input.look,
				.blink = input.blink,
				.pulse = input.pulse,
			});
		}
		return;
	}
	const auto width = std::max(int(kWidth * _scale), 1);
	const auto height = std::max(
		int(std::min(_frameHeight, kWidth * 1.42f) * _scale),
		1);
	if (_atlas.isNull() || _cell.isEmpty()) {
		using Database = QFontDatabase;
		auto font = Database::systemFont(Database::FixedFont);
		font.setBold(true);
		font.setPixelSize(std::max(int(kGlyphSize * _scale), 6));
		const auto metrics = QFontMetrics(font);
		_cell = QSize(
			std::max(metrics.horizontalAdvance(QChar('M')), 4),
			std::max(metrics.height(), 6));
		auto atlas = QImage(
			_cell.width() * EyeBackground::kGlyphSetSize,
			_cell.height(),
			QImage::Format_ARGB32_Premultiplied);
		atlas.fill(Qt::black);
		{
			auto p = QPainter(&atlas);
			p.setFont(font);
			p.setPen(Qt::white);
			const auto ascent = metrics.ascent();
			const auto &set = EyeBackground::kGlyphSet;
			const auto count = EyeBackground::kGlyphSetSize;
			for (auto i = 1; i != count; ++i) {
				const auto x = i * _cell.width();
				p.drawText(x, ascent, QString(QChar(set[i])));
			}
		}
		_atlas = std::move(atlas).convertToFormat(
			QImage::Format_Grayscale8);
	}
	_columns = (width + _cell.width() - 1) / _cell.width();
	_rows = (height + _cell.height() - 1) / _cell.height();
	_eye = QImage(
		_columns * _cell.width(),
		_rows * _cell.height(),
		QImage::Format_RGB32);
	_inks.assign(_columns * _rows, ~uint32(0));
	const auto unit = std::min(width * 0.26, height * 0.28);
	_violet = std::make_unique<Violet>();
	_violet->resize(
		_columns,
		_rows,
		QSizeF(_cell) / unit,
		QSizeF(width / 2., height / 2.) / unit);
	_eyeAt = 0;
	advanceEye(now);
}

void Painter::renderEye() {
	const auto width = _cell.width();
	const auto height = _cell.height();
	const auto red = qRed(kBackground);
	const auto green = qGreen(kBackground);
	const auto blue = qBlue(kBackground);
	for (auto row = 0; row != _rows; ++row) {
		for (auto column = 0; column != _columns; ++column) {
			const auto index = row * _columns + column;
			const auto packed = _violet->ink(column, row);
			if (_inks[index] == packed) {
				continue;
			}
			_inks[index] = packed;
			const auto glyph = int(packed >> 24);
			const auto r = int((packed >> 16) & 0xFFU);
			const auto g = int((packed >> 8) & 0xFFU);
			const auto b = int(packed & 0xFFU);
			const auto from = _atlas.constBits() + glyph * width;
			const auto atlasLine = _atlas.bytesPerLine();
			const auto eyeLine = _eye.bytesPerLine();
			const auto to = _eye.bits()
				+ row * height * eyeLine
				+ column * width * 4;
			for (auto y = 0; y != height; ++y) {
				const auto alphas = from + y * atlasLine;
				const auto line = reinterpret_cast<uint32*>(
					to + y * eyeLine);
				for (auto x = 0; x != width; ++x) {
					const auto a = int(alphas[x]);
					line[x] = qRgb(
						red + (r - red) * a / 255,
						green + (g - green) * a / 255,
						blue + (b - blue) * a / 255);
				}
			}
		}
	}
}

void Painter::paintEye(QPainter &p, crl::time now) {
	advanceEye(now);
	renderEye();
	p.setOpacity(kEyeOpacity);
	p.drawImage(QPointF(), _eye);
	p.setOpacity(1.);
}

void Painter::paintGlass(
		QPainter &p,
		QImage &target,
		QRectF rect,
		float radius) {
	const auto device = p.transform().mapRect(rect).toAlignedRect()
		& target.rect();
	auto path = QPainterPath();
	path.addRoundedRect(rect, radius, radius);
	p.save();
	p.setClipPath(path);
	p.drawImage(
		p.transform().inverted().mapRect(QRectF(device)),
		Blur(target.copy(device), 14));
	p.restore();
	p.setPen(QPen(QColor(255, 255, 255, 22), 2.));
	p.setBrush(QColor(20, 16, 32, 175));
	p.drawPath(path);
}

void Painter::paintHeader(
		QPainter &p,
		QImage &target,
		const State &state) {
	const auto card = QRectF(
		36.,
		kHeaderTop,
		kWidth - 72.,
		kHeaderHeight);
	paintGlass(p, target, card, 44.f);

	const auto avatar = QRectF(68., kHeaderTop + 34., 92., 92.);
	p.setPen(Qt::NoPen);
	if (_look.hideNames || _look.avatar.isNull()) {
		p.setBrush(QColor(60, 52, 84));
		p.drawEllipse(avatar);
		p.setPen(Color(kText));
		p.setFont(_name);
		const auto letter = (_look.hideNames || _look.title.isEmpty())
			? QStringLiteral("?")
			: _look.title.left(1).toUpper();
		p.drawText(avatar, Qt::AlignCenter, letter);
	} else {
		auto circle = QPainterPath();
		circle.addEllipse(avatar);
		p.save();
		p.setClipPath(circle);
		p.drawImage(avatar, _look.avatar);
		p.restore();
	}

	p.setFont(_name);
	p.setPen(Color(kText));
	const auto left = avatar.right() + 26.;
	const auto room = card.right() - 230. - left;
	const auto title = QFontMetricsF(_name).elidedText(
		_look.title,
		Qt::ElideRight,
		room);
	p.drawText(QPointF(left, kHeaderTop + 76.), title);

	auto status = QString();
	auto color = Color(kDim);
	if (state.typing >= 0 && !_messages[state.typing].out) {
		status = _look.typing;
		color = Color(kLilac);
	} else {
		const auto &items = state.items;
		for (auto i = items.rbegin(); i != items.rend(); ++i) {
			if (i->message >= 0 && _look.date) {
				const auto &message = _messages[i->message];
				status = _look.date(message.sent);
				break;
			}
		}
	}
	p.setFont(MakeFont(_look.font, 30.f, 400));
	p.setPen(color);
	p.drawText(QPointF(left, kHeaderTop + 120.), status);

	const auto badge = QRectF(
		card.right() - 196.,
		kHeaderTop + 50.,
		168.,
		60.);
	p.setPen(QPen(Color(kViolet, 0.8f), 2.));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(badge, 30., 30.);
	auto play = QPainterPath();
	play.moveTo(badge.left() + 28., badge.top() + 16.);
	play.lineTo(badge.left() + 28., badge.bottom() - 16.);
	play.lineTo(badge.left() + 50., badge.center().y());
	play.closeSubpath();
	p.fillPath(play, Color(kLilac));
	p.setPen(Color(kText));
	p.setFont(_tag);
	p.drawText(
		QRectF(badge.left() + 58., badge.top(), 100., badge.height()),
		Qt::AlignVCenter | Qt::AlignLeft,
		QStringLiteral("REPLAY"));
}

void Painter::paintBubble(QPainter &p, const Item &item, float top) {
	const auto &message = _messages[item.message];
	const auto &now = shape(item.message, item.revision);
	const auto editing = (item.edit >= 0.f)
		&& (item.edit < 1.f)
		&& (item.revision > 0);
	const auto &was = editing
		? shape(item.message, item.revision - 1)
		: now;
	const auto morph = editing ? EaseOut(item.edit) : 1.f;
	const auto mix = [&](qreal from, qreal to) {
		return Mix(float(from), float(to), morph);
	};
	const auto size = QSizeF(
		mix(was.size.width(), now.size.width()),
		mix(was.size.height(), now.size.height()));
	const auto removed = (item.removed >= 0.f);
	auto shake = 0.f;
	auto fade = 1.f;
	if (removed) {
		const auto half = std::min(item.removed * 2.f, 1.f);
		shake = std::sin(item.removed * 40.f) * 14.f * (1.f - half);
		fade = 1.f - 0.4f * EaseOut(item.removed);
	}
	const auto left = message.out
		? (kWidth - kSide - float(size.width()))
		: kSide;
	const auto rect = QRectF(QPointF(left + shake, top), size);

	p.save();
	const auto opacity = p.opacity() * EaseOut(item.appear);
	const auto anchor = message.out
		? rect.bottomRight()
		: rect.bottomLeft();
	const auto grow = 0.6f + 0.4f * EaseBack(item.appear);
	p.translate(anchor);
	p.scale(grow, grow);
	p.translate(-anchor);

	// The faded deleted bubble must not show the eye through its text.
	const auto path = BubblePath(rect, message.out);
	if (removed) {
		p.setOpacity(opacity);
		p.fillPath(path, Color(kBackground));
	}
	p.setOpacity(opacity * fade);
	if (message.out) {
		auto fill = QLinearGradient(rect.topLeft(), rect.topRight());
		fill.setColorAt(0., Color(kViolet));
		fill.setColorAt(1., Color(kLilac));
		p.fillPath(path, fill);
	} else {
		p.fillPath(path, Color(kIncoming));
		p.strokePath(path, QPen(QColor(255, 255, 255, 16), 2.));
	}
	if (removed) {
		const auto mark = EaseOut(item.removed);
		p.fillPath(path, Color(kBackground, 0.35f * mark));
		p.strokePath(path, QPen(Color(kRed, 0.85f * mark), 3.));
	}

	const auto x = float(rect.x()) + kPadX;
	auto y = float(rect.y()) + kPadY;
	if (!now.author.isEmpty()) {
		const auto index = size_t(std::abs(message.authorIndex))
			% kAuthors.size();
		p.setFont(_tag);
		p.setPen(Color(kAuthors[index]));
		p.drawText(QPointF(x, y + 26.), now.author);
		y += kAuthor;
	}
	if (!now.media.isEmpty()) {
		const auto media = QRectF(QPointF(x, y), now.media);
		auto blurred = _blurred.find(item.message);
		if (_look.blurMedia && blurred == end(_blurred)) {
			blurred = _blurred.emplace(
				item.message,
				Blur(message.thumbnail, 24)).first;
		}
		const auto &image = _look.blurMedia
			? blurred->second
			: message.thumbnail;
		const auto k = std::min(
			image.width() / media.width(),
			image.height() / media.height());
		const auto source = QRectF(
			(image.width() - media.width() * k) / 2.,
			(image.height() - media.height() * k) / 2.,
			media.width() * k,
			media.height() * k);
		auto clip = QPainterPath();
		clip.addRoundedRect(media, 22., 22.);
		p.save();
		p.setClipPath(clip, Qt::IntersectClip);
		p.drawImage(media, image, source);
		p.restore();
	}

	const auto origin = QPointF(x, float(rect.y()) + now.textTop);
	if (editing) {
		const auto gone = EaseOut(std::min(item.edit * 2.f, 1.f));
		const auto sweep = std::min(item.edit * 3.f, 1.f);
		if (gone < 1.f) {
			paintLines(
				p,
				was.text,
				origin - QPointF(0., gone * 20.),
				1.f - gone,
				sweep);
		}
		const auto &full = message.texts[item.revision].text;
		const auto typing = (item.edit - 0.35f) / 0.65f;
		const auto typed = std::clamp(typing, 0.f, 1.f);
		const auto count = int(std::round(full.size() * typed));
		if (count > 0) {
			const auto part = wrap(_text, full.left(count));
			paintLines(p, part, origin, 1.f, 0.f);
			if (count < full.size()) {
				const auto last = int(part.lines.size()) - 1;
				const auto caret = QRectF(
					origin.x() + part.widths[last] + 4.,
					origin.y() + last * kLine + 8.,
					4.,
					kLine - 16.);
				p.fillRect(caret, Color(kText));
			}
		}
	} else {
		const auto sweep = removed
			? std::clamp((item.removed - 0.3f) / 0.5f, 0.f, 1.f)
			: 0.f;
		paintLines(p, now.text, origin, 1.f, sweep);
	}

	const auto timeText = TimeText(message.sent);
	const auto timeWidth = float(
		QFontMetricsF(_small).horizontalAdvance(timeText));
	const auto metaBaseline = float(rect.bottom()) - 20.f;
	auto metaRight = float(rect.right()) - kPadX;
	p.setFont(_small);
	p.setPen(message.out ? QColor(240, 232, 255, 210) : Color(kDim));
	p.drawText(QPointF(metaRight - timeWidth, metaBaseline), timeText);
	metaRight -= timeWidth + 14.f;
	auto tag = QString();
	auto tagColor = QColor();
	auto tagAlpha = 1.f;
	if (removed) {
		tag = _look.deleted;
		tagColor = Color(message.out ? kText : kRed);
		tagAlpha = EaseOut(item.removed * 2.f);
	} else if (_look.history && item.revision > 0) {
		tag = _look.edited;
		tagColor = message.out ? Color(kText) : Color(kLilac);
		tagAlpha = (item.edit >= 0.f)
			? EaseOut(item.edit * 2.f)
			: 1.f;
	}
	if (!tag.isEmpty()) {
		p.setFont(_tag);
		tagColor.setAlphaF(tagAlpha);
		p.setPen(tagColor);
		const auto width = QFontMetricsF(_tag).horizontalAdvance(tag);
		p.drawText(QPointF(metaRight - width, metaBaseline), tag);
	}
	p.restore();
}

void Painter::paintLines(
		QPainter &p,
		const Wrapped &text,
		QPointF origin,
		float alpha,
		float sweep) const {
	const auto metrics = QFontMetricsF(_text);
	const auto baseline = metrics.ascent()
		+ (kLine - metrics.height()) / 2.;
	const auto middle = baseline - metrics.xHeight() / 2.;
	const auto red = QPen(
		Color(kRed, alpha),
		4.,
		Qt::SolidLine,
		Qt::RoundCap);
	p.setFont(_text);
	for (auto i = 0; i != int(text.lines.size()); ++i) {
		const auto top = origin + QPointF(0., i * kLine);
		p.setPen(Color(kText, alpha));
		p.drawText(top + QPointF(0., baseline), text.lines[i]);
		if (sweep > 0.f) {
			const auto y = top + QPointF(0., middle);
			p.setPen(red);
			const auto width = text.widths[i] * sweep;
			p.drawLine(y, y + QPointF(width, 0.));
		}
	}
}

void Painter::paintTyping(
		QPainter &p,
		int message,
		float progress,
		float top) {
	const auto out = _messages[message].out;
	const auto shown = EaseOut(std::min(progress * 5.f, 1.f));
	const auto left = out ? (kWidth - kSide - kTypingWidth) : kSide;
	const auto rect = QRectF(left, top, kTypingWidth, kTypingHeight);
	p.save();
	p.setOpacity(shown);
	p.setPen(Qt::NoPen);
	p.setBrush(out ? Color(kViolet) : Color(kIncoming));
	p.drawPath(BubblePath(rect, out));
	for (auto i = 0; i != 3; ++i) {
		const auto phase = progress * 18.f - i * 0.9f;
		const auto wave = std::max(std::sin(phase), 0.f);
		const auto radius = 9. + 3. * wave;
		const auto center = QPointF(
			rect.left() + 45. + i * 30.,
			rect.center().y() - 6. * wave);
		p.setBrush(Color(kText, 0.45f + 0.55f * wave));
		p.drawEllipse(center, radius, radius);
	}
	p.restore();
}

void Painter::paintChip(
		QPainter &p,
		QImage &target,
		const Item &item,
		float top) {
	const auto text = _look.gap ? _look.gap(item.gap) : QString();
	const auto font = MakeFont(_look.font, 30.f, 600);
	const auto width = float(QFontMetricsF(font).horizontalAdvance(text))
		+ 96.f;
	const auto rect = QRectF(
		(kWidth - width) / 2.,
		top + 8.f,
		width,
		kChip);
	const auto shown = EaseOut(std::min(item.appear * 2.f, 1.f));
	p.save();
	p.setOpacity(p.opacity() * shown);
	paintGlass(p, target, rect, kChip / 2.f);
	p.setPen(QPen(Color(kViolet, 0.6f), 2.));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(rect, kChip / 2., kChip / 2.);
	const auto clock = QPointF(rect.left() + 40., rect.center().y());
	p.setPen(QPen(Color(kLilac), 3.));
	p.drawEllipse(clock, 14., 14.);
	const auto angle = item.appear * 6.2832f * 2.f;
	p.drawLine(
		clock,
		clock + QPointF(9. * std::sin(angle), -9. * std::cos(angle)));
	p.setFont(font);
	p.setPen(Color(kText));
	p.drawText(
		QRectF(rect.left() + 66., rect.top(), width - 80., kChip),
		Qt::AlignVCenter | Qt::AlignLeft,
		text);
	p.restore();
}

void Painter::paintFooter(QPainter &p, const State &state, float frame) {
	const auto y = frame - 170.f;
	const auto line = QRectF(60., y, kWidth - 120., 6.);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 30));
	p.drawRoundedRect(line, 3., 3.);
	const auto knob = float(line.left())
		+ float(line.width()) * state.progress;
	auto fill = QLinearGradient(line.topLeft(), line.topRight());
	fill.setColorAt(0., Color(kViolet));
	fill.setColorAt(1., Color(kLilac));
	p.setBrush(fill);
	p.drawRoundedRect(
		QRectF(line.left(), y, knob - line.left(), 6.),
		3.,
		3.);
	p.setBrush(Color(kText));
	p.drawEllipse(QPointF(knob, y + 3.), 10., 10.);

	const auto mark = QStringLiteral("WHITEGRAM");
	const auto baseline = frame - 86.f;
	const auto right = kWidth - 60.f;
	const auto width = QFontMetricsF(_mark).horizontalAdvance(mark);
	p.setFont(_mark);
	p.setPen(QColor(232, 222, 255, 170));
	p.drawText(QPointF(right - width, baseline), mark);
	const auto eye = QPointF(right - width - 40., baseline - 11.);
	p.setPen(QPen(Color(kLilac, 0.75f), 3.));
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(eye, 22., 12.);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(kLilac, 0.85f));
	p.drawEllipse(eye, 7., 7.);

	p.setFont(_tag);
	p.setPen(Color(kDim, 0.7f));
	p.drawText(QPointF(60., baseline), QStringLiteral("chat replay"));
}

} // namespace WhiteFeatures::ChatReplay
