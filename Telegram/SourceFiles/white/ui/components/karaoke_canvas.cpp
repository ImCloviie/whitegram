/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_canvas.h"

#include "base/basic_types.h"

#include <QtGui/QPaintEngine>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace WhiteUi {
namespace {

constexpr auto kSheetWidth = 2048;
constexpr auto kSheetHeight = 1024;
// Ready discs of these sizes stand side by side, a disc has an empty pixel around it.
constexpr auto kDiscs = std::array{ 256, 128, 64, 32, 16, 8 };
constexpr auto kReadyHeight = kDiscs[0] + 2;

struct Corner {
	QPointF place;
	QPointF point;
};

[[nodiscard]] int DiscLeft(int index) {
	auto result = 0;
	for (auto i = 0; i != index; ++i) {
		result += kDiscs[i] + 2;
	}
	return result;
}

[[nodiscard]] QRectF WhiteSpot() {
	return QRectF(DiscLeft(int(kDiscs.size())) + 4., 4., 0., 0.);
}

[[nodiscard]] QImage MakeSheet() {
	auto result = QImage(kSheetWidth, kSheetHeight, QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(Qt::white);
	for (auto i = 0; i != int(kDiscs.size()); ++i) {
		p.drawEllipse(QRectF(DiscLeft(i) + 1., 1., kDiscs[i], kDiscs[i]));
	}
	p.fillRect(QRectF(WhiteSpot().center() - QPointF(4., 4.), QSizeF(8., 8.)), Qt::white);
	return result;
}

[[nodiscard]] bool Solid(const QPen &pen) {
	return pen.style() == Qt::SolidLine && pen.brush().style() == Qt::SolidPattern;
}

} // namespace

class KaraokeCanvasEngine final : public QPaintEngine {
public:
	KaraokeCanvasEngine() : QPaintEngine(QPaintEngine::AllFeatures) {
		_frame.sheet = MakeSheet();
	}

	void start(QSize size, double blur, const QTransform &root, double opacity) {
		finishShapes();
		_frame.size = size;
		_frame.blur = blur;
		_frame.vertices.clear();
		_frame.plates.clear();
		_frame.textures.clear();
		_frame.draws.clear();
		_frame.snapshots.clear();
		if (_frame.sheetRows > kReadyHeight) {
			auto p = QPainter(&_frame.sheet);
			p.setCompositionMode(QPainter::CompositionMode_Source);
			p.fillRect(0, kReadyHeight, kSheetWidth, _frame.sheetRows - kReadyHeight, Qt::transparent);
		}
		_frame.sheetFrom = kReadyHeight;
		_frame.sheetRows = kReadyHeight;
		_shelfTop = kReadyHeight;
		_shelfLeft = 0;
		_shelfHeight = 0;
		_root = root;
		_rootOpacity = opacity;
		_group = 1.;
	}

	void finishShapes() {
		if (_shapes.isActive()) {
			_shapes.end();
		}
	}

	void setGroupOpacity(double opacity) {
		_group = opacity;
	}

	void snapshot() {
		_frame.snapshots.push_back(int(_frame.draws.size()));
	}

	void glass(const QTransform &transform, double opacity, const KaraokeGlassPlate &plate);

	[[nodiscard]] KaraokeFrame &frame() {
		return _frame;
	}

	bool begin(QPaintDevice *device) override {
		_clip = QRectF(QPointF(), QSizeF(_frame.size));
		_clipPath = std::nullopt;
		return true;
	}
	bool end() override {
		return true;
	}
	Type type() const override {
		return QPaintEngine::User;
	}
	void updateState(const QPaintEngineState &state) override;

	void drawPixmap(const QRectF &r, const QPixmap &pm, const QRectF &sr) override {
		drawPicture(r, pm.cacheKey(), [&] { return pm.toImage(); }, pm.size(), sr);
	}
	void drawImage(const QRectF &r, const QImage &image, const QRectF &sr, Qt::ImageConversionFlags) override {
		drawPicture(r, image.cacheKey(), [&] { return image; }, image.size(), sr);
	}
	void drawPath(const QPainterPath &path) override {
		drawShape(path.controlPointRect(), [&](QPainter &p) { p.drawPath(path); });
	}
	void drawPolygon(const QPointF *points, int count, PolygonDrawMode mode) override {
		auto bounds = QPolygonF();
		bounds.reserve(count);
		std::copy(points, points + count, std::back_inserter(bounds));
		drawShape(bounds.boundingRect(), [&](QPainter &p) {
			if (mode == PolylineMode) {
				p.drawPolyline(points, count);
			} else {
				p.drawPolygon(points, count, (mode == WindingMode) ? Qt::WindingFill : Qt::OddEvenFill);
			}
		});
	}
	void drawPolygon(const QPoint *points, int count, PolygonDrawMode mode) override {
		auto real = std::vector<QPointF>(points, points + count);
		drawPolygon(real.data(), count, mode);
	}
	void drawRects(const QRectF *rects, int count) override;
	void drawRects(const QRect *rects, int count) override {
		for (auto i = 0; i != count; ++i) {
			const auto real = QRectF(rects[i]);
			drawRects(&real, 1);
		}
	}
	void drawEllipse(const QRectF &r) override;
	void drawEllipse(const QRect &r) override {
		drawEllipse(QRectF(r));
	}
	void drawLines(const QLineF *lines, int count) override;
	void drawLines(const QLine *lines, int count) override {
		for (auto i = 0; i != count; ++i) {
			const auto real = QLineF(lines[i]);
			drawLines(&real, 1);
		}
	}
	void drawTextItem(const QPointF &at, const QTextItem &item) override {
		const auto pad = item.ascent() * 0.3;
		drawShape(
			QRectF(at.x() - pad, at.y() - item.ascent() - pad, item.width() + 2 * pad, item.ascent() + item.descent() + 2 * pad),
			[&](QPainter &p) { p.drawTextItem(at, item); });
	}

private:
	template <typename Image>
	void drawPicture(const QRectF &r, qint64 key, Image &&image, QSize size, const QRectF &sr);
	template <typename Paint>
	void drawShape(const QRectF &bounds, Paint &&paint);
	// Paints on the shape sheet, or on a picture of its own when the place there is over.
	template <typename Paint>
	void rasterize(const QRect &area, Paint &&paint);
	void fill(const std::array<QPointF, 4> &places, const QRectF &source, QSizeF size, int texture, QColor color, double opacity);
	void add(const std::array<Corner, 4> &corners, int texture, QColor color, double opacity);
	[[nodiscard]] double opacity() const {
		return _opacity * _group * _rootOpacity;
	}
	[[nodiscard]] double scale() const {
		return std::sqrt(std::abs(_transform.determinant()));
	}
	// Equal scales without a shear: a circle stays a circle.
	[[nodiscard]] bool uniform() const {
		const auto &t = _transform;
		return !t.isAffine()
			? false
			: (std::abs(t.m11() * t.m21() + t.m12() * t.m22()) < 1e-3 * std::abs(t.determinant())
				&& std::abs(std::hypot(t.m11(), t.m12()) - std::hypot(t.m21(), t.m22())) < 1e-3 * scale());
	}

	KaraokeFrame _frame;
	QPainter _shapes;
	int _shelfTop = 0;
	int _shelfLeft = 0;
	int _shelfHeight = 0;

	QTransform _root;
	double _rootOpacity = 1.;
	double _group = 1.;

	QTransform _transform;
	QPen _pen;
	QBrush _brush;
	QPointF _brushOrigin;
	double _opacity = 1.;
	QPainter::RenderHints _hints;
	QRectF _clip;
	// A clip that is not a rectangle of the screen, in pixels; what it cuts is painted on the sheet.
	std::optional<QPainterPath> _clipPath;

};

void KaraokeCanvasEngine::updateState(const QPaintEngineState &state) {
	const auto dirty = state.state();
	_transform = state.transform();
	if (dirty & DirtyPen) {
		_pen = state.pen();
	}
	if (dirty & DirtyBrush) {
		_brush = state.brush();
	}
	if (dirty & DirtyBrushOrigin) {
		_brushOrigin = state.brushOrigin();
	}
	if (dirty & DirtyOpacity) {
		_opacity = state.opacity();
	}
	if (dirty & DirtyHints) {
		_hints = state.renderHints();
	}
	const auto byPath = bool(dirty & DirtyClipPath);
	const auto byRegion = bool(dirty & DirtyClipRegion);
	const auto off = (dirty & DirtyClipEnabled) && !state.isClipEnabled();
	if (!byPath && !byRegion && !off) {
		return;
	}
	const auto operation = off ? Qt::NoClip : state.clipOperation();
	if (operation != Qt::IntersectClip) {
		_clip = QRectF(QPointF(), QSizeF(_frame.size));
		_clipPath = std::nullopt;
	}
	if (operation == Qt::NoClip) {
		return;
	}
	auto path = QPainterPath();
	if (byPath) {
		path = state.clipPath();
	} else {
		path.addRegion(state.clipRegion());
	}
	path = _transform.map(path);
	auto box = QRectF();
	const auto plain = (path.elementCount() == 5) && [&] {
		const auto bounds = path.boundingRect();
		auto rect = QPainterPath();
		rect.addRect(bounds);
		box = bounds;
		for (auto i = 0; i != 5; ++i) {
			const auto element = path.elementAt(i);
			const auto edgeX = std::min(std::abs(element.x - bounds.left()), std::abs(element.x - bounds.right()));
			const auto edgeY = std::min(std::abs(element.y - bounds.top()), std::abs(element.y - bounds.bottom()));
			if (element.type == QPainterPath::CurveToElement || edgeX > 0.01 || edgeY > 0.01) {
				return false;
			}
		}
		return true;
	}();
	_clip = _clip.intersected(plain ? box : path.boundingRect());
	if (!plain) {
		_clipPath = _clipPath ? _clipPath->intersected(path) : path;
	}
}

void KaraokeCanvasEngine::add(const std::array<Corner, 4> &corners, int texture, QColor color, double opacity) {
	// Four sides can add at most one corner each.
	auto shape = std::array<Corner, 12>();
	auto count = 4;
	std::copy(corners.begin(), corners.end(), shape.begin());
	const auto outside = [&](const Corner &corner) {
		return corner.place.x() < _clip.left()
			|| corner.place.x() > _clip.right()
			|| corner.place.y() < _clip.top()
			|| corner.place.y() > _clip.bottom();
	};
	if (std::ranges::any_of(corners, outside)) {
		const auto cut = [&](auto &&depth) {
			auto result = std::array<Corner, 12>();
			auto size = 0;
			for (auto i = 0; i != count; ++i) {
				const auto &from = shape[i];
				const auto &to = shape[(i + 1) % count];
				const auto a = depth(from.place);
				const auto b = depth(to.place);
				if (a >= 0.) {
					result[size++] = from;
				}
				if ((a >= 0.) != (b >= 0.)) {
					const auto t = a / (a - b);
					result[size++] = {
						from.place + (to.place - from.place) * t,
						from.point + (to.point - from.point) * t,
					};
				}
			}
			shape = result;
			count = size;
		};
		cut([&](QPointF p) { return p.x() - _clip.left(); });
		cut([&](QPointF p) { return _clip.right() - p.x(); });
		cut([&](QPointF p) { return p.y() - _clip.top(); });
		cut([&](QPointF p) { return _clip.bottom() - p.y(); });
		if (count < 3) {
			return;
		}
	}
	const auto alpha = float(color.alphaF() * opacity);
	const auto vertex = [&](const Corner &corner) {
		const auto place = _root.map(corner.place);
		_frame.vertices.push_back({
			float(place.x()), float(place.y()), float(corner.point.x()), float(corner.point.y()),
			color.redF() * alpha, color.greenF() * alpha, color.blueF() * alpha, alpha,
		});
	};
	const auto first = int(_frame.vertices.size());
	for (auto i = 2; i < count; ++i) {
		vertex(shape[0]);
		vertex(shape[i - 1]);
		vertex(shape[i]);
	}
	const auto added = int(_frame.vertices.size()) - first;
	const auto fresh = _frame.draws.empty()
		|| (_frame.draws.back().texture != texture)
		|| (!_frame.snapshots.empty() && _frame.snapshots.back() == int(_frame.draws.size()));
	if (fresh) {
		_frame.draws.push_back({ .texture = texture, .first = first, .count = added });
	} else {
		_frame.draws.back().count += added;
	}
}

void KaraokeCanvasEngine::fill(
		const std::array<QPointF, 4> &places,
		const QRectF &source,
		QSizeF size,
		int texture,
		QColor color,
		double opacity) {
	const auto x1 = source.left() / size.width(), x2 = source.right() / size.width();
	const auto y1 = source.top() / size.height(), y2 = source.bottom() / size.height();
	add({ {
		{ places[0], { x1, y1 } },
		{ places[1], { x2, y1 } },
		{ places[2], { x2, y2 } },
		{ places[3], { x1, y2 } },
	} }, texture, color, opacity);
}

template <typename Image>
void KaraokeCanvasEngine::drawPicture(const QRectF &r, qint64 key, Image &&image, QSize size, const QRectF &sr) {
	if (opacity() <= 0.001 || size.isEmpty() || r.isEmpty() || !_transform.mapRect(r).intersects(_clip)) {
		return;
	}
	if (_clipPath) {
		const auto area = _transform.mapRect(r).intersected(_clip).toAlignedRect();
		rasterize(area, [&](QPainter &p) { p.drawImage(r, image(), sr); });
		return;
	}
	auto target = r;
	const auto moved = (_transform.type() <= QTransform::TxTranslate);
	const auto ratio = paintDevice()->devicePixelRatioF();
	const auto sameSize = std::abs(r.width() * _transform.m11() - sr.width()) < 0.01
		&& std::abs(r.height() * _transform.m22() - sr.height()) < 0.01;
	auto places = std::array<QPointF, 4>{
		_transform.map(target.topLeft()),
		_transform.map(target.topRight()),
		_transform.map(target.bottomRight()),
		_transform.map(target.bottomLeft()),
	};
	// The painter keeps an unscaled picture on whole pixels, so text stays crisp.
	if (sameSize && (moved || _transform.type() == QTransform::TxScale && _transform.m11() == ratio && _transform.m22() == ratio)
		&& !(_hints & QPainter::SmoothPixmapTransform)) {
		const auto shift = QPointF(std::round(places[0].x()), std::round(places[0].y())) - places[0];
		for (auto &place : places) {
			place += shift;
		}
	}
	auto index = int(_frame.textures.size()) - 1;
	for (; index >= 0 && _frame.textures[index].key != key; --index) {
	}
	if (index < 0) {
		index = int(_frame.textures.size());
		_frame.textures.push_back({ key, image() });
	}
	fill(places, sr, size, index, Qt::white, opacity());
}

template <typename Paint>
void KaraokeCanvasEngine::rasterize(const QRect &area, Paint &&paint) {
	if (area.isEmpty()) {
		return;
	}
	const auto draw = [&](QPainter &p, QPoint to) {
		const auto shift = QTransform::fromTranslate(to.x() - area.x(), to.y() - area.y());
		p.resetTransform();
		p.setClipRect(QRect(to, area.size()));
		if (_clipPath) {
			p.setClipPath(shift.map(*_clipPath), Qt::IntersectClip);
		}
		p.setTransform(_transform * shift);
		p.setRenderHints(p.renderHints(), false);
		p.setRenderHints(_hints);
		p.setPen(_pen);
		p.setBrush(_brush);
		p.setBrushOrigin(_brushOrigin);
		paint(p);
	};
	const auto bounds = QRectF(area);
	const auto places = std::array<QPointF, 4>{
		bounds.topLeft(), bounds.topRight(), bounds.bottomRight(), bounds.bottomLeft(),
	};
	// An empty pixel between neighbours keeps a moved or scaled shape from taking the next one's edge.
	const auto size = area.size() + QSize(1, 1);
	if (size.width() <= kSheetWidth && size.height() <= kSheetHeight / 4) {
		if (_shelfLeft + size.width() > kSheetWidth) {
			_shelfTop += _shelfHeight;
			_shelfLeft = _shelfHeight = 0;
		}
		if (_shelfTop + size.height() <= kSheetHeight) {
			const auto at = QPoint(_shelfLeft, _shelfTop);
			_shelfLeft += size.width();
			_shelfHeight = std::max(_shelfHeight, size.height());
			_frame.sheetRows = std::max(_frame.sheetRows, _shelfTop + _shelfHeight);
			if (!_shapes.isActive()) {
				_shapes.begin(&_frame.sheet);
			}
			draw(_shapes, at);
			fill(places, QRectF(at, area.size()), _frame.sheet.size(), KaraokeFrame::kSheet, Qt::white, opacity());
			return;
		}
	}
	auto image = QImage(area.size(), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	{
		auto p = QPainter(&image);
		draw(p, QPoint());
	}
	const auto index = int(_frame.textures.size());
	_frame.textures.push_back({ image.cacheKey(), image });
	fill(places, QRectF(QPointF(), QSizeF(area.size())), area.size(), index, Qt::white, opacity());
}

template <typename Paint>
void KaraokeCanvasEngine::drawShape(const QRectF &bounds, Paint &&paint) {
	if (opacity() <= 0.001) {
		return;
	}
	const auto line = (_pen.style() == Qt::NoPen) ? 0. : std::max(_pen.widthF(), _pen.isCosmetic() ? 1. : 0.);
	const auto pad = line * ((_pen.joinStyle() == Qt::MiterJoin) ? 1.5 : 0.75);
	const auto area = _transform.mapRect(bounds.adjusted(-pad, -pad, pad, pad)).adjusted(-1.5, -1.5, 1.5, 1.5);
	rasterize(area.intersected(_clip).toAlignedRect(), paint);
}

void KaraokeCanvasEngine::drawRects(const QRectF *rects, int count) {
	const auto solid = !_clipPath && (_pen.style() == Qt::NoPen) && (_brush.style() == Qt::SolidPattern);
	for (auto i = 0; i != count; ++i) {
		const auto &r = rects[i];
		if (!solid) {
			drawShape(r, [&](QPainter &p) { p.drawRect(r); });
		} else if (_brush.color().alpha() > 0) {
			fill(
				{ _transform.map(r.topLeft()), _transform.map(r.topRight()), _transform.map(r.bottomRight()), _transform.map(r.bottomLeft()) },
				WhiteSpot(),
				_frame.sheet.size(),
				KaraokeFrame::kSheet,
				_brush.color(),
				opacity());
		}
	}
}

void KaraokeCanvasEngine::drawEllipse(const QRectF &r) {
	const auto diameter = std::max(
		r.width() * std::hypot(_transform.m11(), _transform.m12()),
		r.height() * std::hypot(_transform.m21(), _transform.m22()));
	if (_clipPath || (_pen.style() != Qt::NoPen) || (_brush.style() != Qt::SolidPattern) || diameter > kDiscs[0]) {
		drawShape(r, [&](QPainter &p) { p.drawEllipse(r); });
		return;
	}
	if (_brush.color().alpha() == 0) {
		return;
	}
	auto index = 0;
	while (index + 1 < int(kDiscs.size()) && kDiscs[index + 1] >= diameter) {
		++index;
	}
	const auto disc = double(kDiscs[index]);
	const auto padX = r.width() / disc, padY = r.height() / disc;
	const auto box = r.adjusted(-padX, -padY, padX, padY);
	fill(
		{ _transform.map(box.topLeft()), _transform.map(box.topRight()), _transform.map(box.bottomRight()), _transform.map(box.bottomLeft()) },
		QRectF(DiscLeft(index), 0., disc + 2., disc + 2.),
		_frame.sheet.size(),
		KaraokeFrame::kSheet,
		_brush.color(),
		opacity());
}

void KaraokeCanvasEngine::drawLines(const QLineF *lines, int count) {
	const auto thick = _pen.isCosmetic() ? std::max(_pen.widthF(), 1.) : (_pen.widthF() * scale());
	const auto simple = !_clipPath
		&& Solid(_pen)
		&& uniform()
		&& (thick <= kDiscs[0]);
	const auto round = (_pen.capStyle() == Qt::RoundCap);
	for (auto i = 0; i != count; ++i) {
		const auto line = lines[i];
		if (!simple) {
			drawShape(QRectF(line.p1(), line.p2()).normalized(), [&](QPainter &p) { p.drawLine(line); });
			continue;
		}
		// Two halves of a ready disc with its middle column stretched between them.
		auto index = 0;
		while (index + 1 < int(kDiscs.size()) && kDiscs[index + 1] >= thick) {
			++index;
		}
		const auto disc = double(kDiscs[index]);
		const auto half = thick / 2. * (disc + 2.) / disc;
		const auto from = _transform.map(line.p1()), to = _transform.map(line.p2());
		const auto length = std::hypot(to.x() - from.x(), to.y() - from.y());
		const auto way = (length > 1e-6) ? ((to - from) / length) : QPointF(1., 0.);
		const auto side = QPointF(-way.y(), way.x()) * half;
		// A straight end is a pixel of the same half disc, only for its soft edge.
		const auto beyond = way * (round ? half : (_pen.capStyle() == Qt::SquareCap) ? (thick / 2. + 0.5) : 0.5);
		const auto cap = round ? beyond : (way * std::min(1., length / 2.));
		const auto start = from - beyond, finish = to + beyond;
		const auto left = double(DiscLeft(index)), middle = left + (disc + 2.) / 2., tall = disc + 2.;
		const auto part = [&](QPointF a, QPointF b, const QRectF &source) {
			fill({ a - side, b - side, b + side, a + side }, source, _frame.sheet.size(), KaraokeFrame::kSheet, _pen.color(), opacity());
		};
		part(start, start + cap, QRectF(left, 0., tall / 2., tall));
		part(start + cap, finish - cap, QRectF(middle, 0., 0., tall));
		part(finish - cap, finish, QRectF(middle, 0., tall / 2., tall));
	}
}

void KaraokeCanvasEngine::glass(const QTransform &transform, double opacity, const KaraokeGlassPlate &plate) {
	const auto shown = float(opacity * _group * _rootOpacity);
	if (shown <= 0.001f || plate.rect.isEmpty()) {
		return;
	}
	const auto whole = transform * _root;
	const auto scale = std::sqrt(std::abs(whole.determinant()));
	const auto center = whole.map(plate.rect.center());
	const auto half = QPointF(plate.rect.width(), plate.rect.height()) * scale / 2.;
	const auto unit = plate.unit * scale;
	const auto margin = (plate.shadow > 0.) ? (46. * unit) : 1.;
	const auto reach = half + QPointF(margin, margin);
	const auto first = int(_frame.plates.size());
	const auto tint = plate.tint;
	for (const auto &[x, y] : { std::pair(-1, -1), { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } }) {
		const auto local = QPointF(reach.x() * x, reach.y() * y);
		_frame.plates.push_back({
			{ float(center.x() + local.x()), float(center.y() + local.y()) },
			{ float(local.x()), float(local.y()) },
			{ float(half.x()), float(half.y()), float(std::min({ plate.radius * scale, half.x(), half.y() })), float(unit) },
			{ float(plate.dark), float(plate.veil), float(plate.rim), float(plate.frost) },
			{ tint.redF(), tint.greenF(), tint.blueF(), tint.alphaF() },
			{ shown, float(plate.refraction), float(plate.light), float(plate.shadow) },
		});
	}
	_frame.draws.push_back({
		.texture = KaraokeFrame::kGlass,
		.first = first,
		.count = 6,
		.snapshot = std::max(int(_frame.snapshots.size()) - 1, 0),
	});
}

KaraokeCanvas::KaraokeCanvas() : _engine(std::make_unique<KaraokeCanvasEngine>()) {
}

KaraokeCanvas::~KaraokeCanvas() = default;

void KaraokeCanvas::start(QSize size, int ratio, double blur, const QTransform &root, double opacity) {
	_size = size;
	_ratio = ratio;
	_engine->start(size * ratio, blur, root, opacity);
}

void KaraokeCanvas::setGroupOpacity(double opacity) {
	_engine->setGroupOpacity(opacity);
}

void KaraokeCanvas::snapshot() {
	_engine->snapshot();
}

void KaraokeCanvas::glass(const QPainter &p, const KaraokeGlassPlate &plate) {
	_engine->glass(p.deviceTransform(), p.opacity(), plate);
}

KaraokeFrame &KaraokeCanvas::frame() {
	_engine->finishShapes();
	return _engine->frame();
}

QPaintEngine *KaraokeCanvas::paintEngine() const {
	return _engine.get();
}

int KaraokeCanvas::metric(PaintDeviceMetric metric) const {
	switch (metric) {
	case PdmWidth: return _size.width();
	case PdmHeight: return _size.height();
	case PdmDepth: return 32;
	case PdmDevicePixelRatio: return _ratio;
	case PdmDevicePixelRatioScaled: return int(_ratio * devicePixelRatioFScale());
	case PdmDpiX:
	case PdmDpiY:
	case PdmPhysicalDpiX:
	case PdmPhysicalDpiY: return 96;
	default: return QPaintDevice::metric(metric);
	}
}

} // namespace WhiteUi
