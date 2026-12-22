/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/lyrics_backdrop_gpu.h"

#include "ui/gl/gl_surface.h"
#include "ui/rp_widget.h"

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API

#include "white/ui/components/karaoke_canvas.h"
#include "ui/rhi/rhi_renderer.h"
#include "ui/rhi/rhi_shader.h"
#include "logs.h"

#include <rhi/qrhi.h>
#include <QRhiWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace WhiteUi {
namespace {

// The scene behind the glass is drawn at a quarter of the size and blurred at an eighth.
constexpr auto kSceneShrink = 4;
constexpr auto kBlurShrink = 8;
constexpr auto kSnapshots = 2;
constexpr auto kKeepFrames = 180;

// The block of the karaoke shaders.
struct Uniforms {
	float viewport[2] = {};
	float flipY = 1.f;
	float flipTexture = 0.f;
	float blur[4] = {};
};
static_assert(sizeof(Uniforms) == 32);

enum UniformSlot {
	kDrawSlot,
	kAcrossSlot,
	kDownSlot,
	kUniformSlots,
};

[[nodiscard]] QImage Prepared(const QImage &image) {
	const auto ready = (image.format() == QImage::Format_RGB32)
		|| (image.format() == QImage::Format_ARGB32_Premultiplied);
	return ready ? image : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

template <typename Resource>
void Destroy(Resource *&resource) {
	delete std::exchange(resource, nullptr);
}

} // namespace

class LyricsBackdropRenderer final
	: public Ui::GL::Renderer
	, public Ui::Rhi::Renderer {
public:
	LyricsBackdropRenderer(Fn<KaraokeFrame*()> record, bool anyAdapter);
	~LyricsBackdropRenderer();

	[[nodiscard]] bool failed() const;
	[[nodiscard]] bool deviceLost() const;
	void fail(const char *step);

	void initialize(
		QRhi *rhi,
		QRhiRenderTarget *rt,
		QRhiCommandBuffer *cb) override;
	void render(
		QRhi *rhi,
		QRhiRenderTarget *rt,
		QRhiCommandBuffer *cb) override;
	void releaseResources() override;

private:
	// A picture on the card: found by its key, taken over by another one of the same size when no longer drawn.
	struct Stored {
		QRhiTexture *texture = nullptr;
		QRhiShaderResourceBindings *bindings = nullptr;
		int used = 0;
	};
	struct Target {
		QRhiTexture *texture = nullptr;
		QRhiTextureRenderTarget *target = nullptr;
		QRhiShaderResourceBindings *bindings = nullptr;
	};
	struct Snapshot {
		Target scene;
		Target blurred;
		QRhiShaderResourceBindings *glass = nullptr;
	};
	struct Pipelines {
		QRhiGraphicsPipeline *sprite = nullptr;
		QRhiGraphicsPipeline *glass = nullptr;
	};

	[[nodiscard]] QRhiShaderResourceBindings *createBindings(
		std::initializer_list<QRhiTexture*> textures,
		int slot);
	[[nodiscard]] bool createTarget(Target &target, QSize size, int slot);
	void destroyTarget(Target &target);
	[[nodiscard]] QRhiGraphicsPipeline *createPipeline(
		const QString &vertex,
		const QString &fragment,
		bool glass,
		bool blend,
		QRhiShaderResourceBindings *bindings,
		QRhiRenderPassDescriptor *pass);
	[[nodiscard]] bool createTargets(QSize size);
	void destroyTargets();
	[[nodiscard]] bool createPipelines(QRhiRenderTarget *rt);
	[[nodiscard]] bool storeTextures(KaraokeFrame &frame, QRhiResourceUpdateBatch *updates);
	[[nodiscard]] bool fillBuffer(
		QRhiBuffer *&buffer,
		const void *data,
		int size,
		QRhiResourceUpdateBatch *updates);
	void draw(
		QRhiCommandBuffer *cb,
		const KaraokeFrame &frame,
		int count,
		QSize size,
		const Pipelines &pipelines);
	void blur(QRhiCommandBuffer *cb, Target &from, Target &to, int quad);

	const Fn<KaraokeFrame*()> _record;
	const bool _anyAdapter = false;

	QRhi *_rhi = nullptr;
	QRhiRenderTarget *_rt = nullptr;
	QRhiBuffer *_vertices = nullptr;
	QRhiBuffer *_plates = nullptr;
	QRhiBuffer *_uniforms = nullptr;
	QRhiSampler *_sampler = nullptr;
	QRhiRenderPassDescriptor *_smallPass = nullptr;
	Pipelines _main;
	Pipelines _small;
	QRhiGraphicsPipeline *_blur = nullptr;
	std::array<Snapshot, kSnapshots> _snapshots;
	Target _between;
	QSize _targetsFor;
	Stored _sheet;
	std::unordered_map<qint64, Stored> _stored;
	std::vector<QRhiShaderResourceBindings*> _frameBindings;
	int _uniformStep = 0;
	int _frame = 0;

	bool _initialized = false;
	bool _failed = false;

};

LyricsBackdropRenderer::LyricsBackdropRenderer(
	Fn<KaraokeFrame*()> record,
	bool anyAdapter)
: _record(std::move(record))
, _anyAdapter(anyAdapter) {
}

LyricsBackdropRenderer::~LyricsBackdropRenderer() {
	releaseResources();
}

bool LyricsBackdropRenderer::failed() const {
	return _failed;
}

bool LyricsBackdropRenderer::deviceLost() const {
	return _rhi && _rhi->isDeviceLost();
}

void LyricsBackdropRenderer::fail(const char *step) {
	if (_failed) {
		return;
	}
	LOG(("Karaoke render: video card off (%1), the processor draws.").arg(QString::fromLatin1(step)));
	releaseResources();
	_failed = true;
}

void LyricsBackdropRenderer::initialize(
		QRhi *rhi,
		QRhiRenderTarget *rt,
		QRhiCommandBuffer *cb) {
	if (_failed || !rhi || !rt || (_initialized && _rhi == rhi && _rt == rt)) {
		return;
	}
	releaseResources();
	// WHY: a software adapter draws on the processor anyway, slower than the painter.
	if (!_anyAdapter && rhi->driverInfo().deviceType == QRhiDriverInfo::CpuDevice) {
		fail("software adapter");
		return;
	}
	_rhi = rhi;
	_rt = rt;
	_uniformStep = rhi->ubufAligned(sizeof(Uniforms));
	_uniforms = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, kUniformSlots * _uniformStep);
	_sampler = rhi->newSampler(
		QRhiSampler::Linear,
		QRhiSampler::Linear,
		QRhiSampler::None,
		QRhiSampler::ClampToEdge,
		QRhiSampler::ClampToEdge);
	if (!_uniforms->create() || !_sampler->create()) {
		fail("buffers");
		return;
	} else if (!createTargets(rt->pixelSize())) {
		fail("targets");
		return;
	} else if (!createPipelines(rt)) {
		fail("pipeline");
		return;
	}
	_initialized = true;
	LOG(("Karaoke render: video card, %1 on %2."
		).arg(QString::fromLatin1(rhi->backendName())
		).arg(QString::fromUtf8(rhi->driverInfo().deviceName)));
}

QRhiShaderResourceBindings *LyricsBackdropRenderer::createBindings(
		std::initializer_list<QRhiTexture*> textures,
		int slot) {
	auto list = std::vector<QRhiShaderResourceBinding>{
		QRhiShaderResourceBinding::uniformBuffer(
			0,
			QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
			_uniforms,
			slot * _uniformStep,
			sizeof(Uniforms)),
	};
	for (const auto texture : textures) {
		list.push_back(QRhiShaderResourceBinding::sampledTexture(
			int(list.size()),
			QRhiShaderResourceBinding::FragmentStage,
			texture,
			_sampler));
	}
	auto result = _rhi->newShaderResourceBindings();
	result->setBindings(list.begin(), list.end());
	if (!result->create()) {
		Destroy(result);
	}
	return result;
}

bool LyricsBackdropRenderer::createTarget(Target &target, QSize size, int slot) {
	target.texture = _rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget);
	if (!target.texture->create()) {
		return false;
	}
	target.target = _rhi->newTextureRenderTarget({ { target.texture } });
	if (!_smallPass) {
		_smallPass = target.target->newCompatibleRenderPassDescriptor();
	}
	target.target->setRenderPassDescriptor(_smallPass);
	target.bindings = createBindings({ target.texture }, slot);
	return target.target->create() && target.bindings;
}

void LyricsBackdropRenderer::destroyTarget(Target &target) {
	Destroy(target.bindings);
	Destroy(target.target);
	Destroy(target.texture);
}

bool LyricsBackdropRenderer::createTargets(QSize size) {
	destroyTargets();
	const auto shrunk = [&](int times) {
		return QSize(std::max(size.width() / times, 1), std::max(size.height() / times, 1));
	};
	if (!createTarget(_between, shrunk(kBlurShrink), kDownSlot)) {
		return false;
	}
	for (auto &snapshot : _snapshots) {
		if (!createTarget(snapshot.scene, shrunk(kSceneShrink), kAcrossSlot)
			|| !createTarget(snapshot.blurred, shrunk(kBlurShrink), kAcrossSlot)) {
			return false;
		}
		snapshot.glass = createBindings({ snapshot.blurred.texture, snapshot.scene.texture }, kDrawSlot);
		if (!snapshot.glass) {
			return false;
		}
	}
	_targetsFor = size;
	return true;
}

void LyricsBackdropRenderer::destroyTargets() {
	for (auto &snapshot : _snapshots) {
		Destroy(snapshot.glass);
		destroyTarget(snapshot.scene);
		destroyTarget(snapshot.blurred);
	}
	destroyTarget(_between);
	_targetsFor = QSize();
}

QRhiGraphicsPipeline *LyricsBackdropRenderer::createPipeline(
		const QString &vertex,
		const QString &fragment,
		bool glass,
		bool blend,
		QRhiShaderResourceBindings *bindings,
		QRhiRenderPassDescriptor *pass) {
	const auto vertexShader = Ui::Rhi::ShaderFromFile(vertex);
	const auto fragmentShader = Ui::Rhi::ShaderFromFile(fragment);
	if (!vertexShader.isValid() || !fragmentShader.isValid()) {
		return nullptr;
	}
	auto result = _rhi->newGraphicsPipeline();
	result->setShaderStages({
		{ QRhiShaderStage::Vertex, vertexShader },
		{ QRhiShaderStage::Fragment, fragmentShader },
	});
	QRhiVertexInputLayout layout;
	using Attribute = QRhiVertexInputAttribute;
	if (glass) {
		using Vertex = KaraokeFrame::GlassVertex;
		layout.setBindings({ { quint32(sizeof(Vertex)) } });
		layout.setAttributes({
			{ 0, 0, Attribute::Float2, offsetof(Vertex, place) },
			{ 0, 1, Attribute::Float2, offsetof(Vertex, local) },
			{ 0, 2, Attribute::Float4, offsetof(Vertex, shape) },
			{ 0, 3, Attribute::Float4, offsetof(Vertex, look) },
			{ 0, 4, Attribute::Float4, offsetof(Vertex, tint) },
			{ 0, 5, Attribute::Float4, offsetof(Vertex, more) },
		});
	} else {
		using Vertex = KaraokeFrame::Vertex;
		layout.setBindings({ { quint32(sizeof(Vertex)) } });
		layout.setAttributes({
			{ 0, 0, Attribute::Float2, offsetof(Vertex, x) },
			{ 0, 1, Attribute::Float2, offsetof(Vertex, u) },
			{ 0, 2, Attribute::Float4, offsetof(Vertex, r) },
		});
	}
	result->setVertexInputLayout(layout);
	// Images are premultiplied, like everything the painter draws.
	QRhiGraphicsPipeline::TargetBlend mix;
	mix.enable = blend;
	mix.srcColor = QRhiGraphicsPipeline::One;
	mix.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
	mix.srcAlpha = QRhiGraphicsPipeline::One;
	mix.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
	result->setTargetBlends({ mix });
	result->setTopology(QRhiGraphicsPipeline::Triangles);
	result->setShaderResourceBindings(bindings);
	result->setRenderPassDescriptor(pass);
	if (!result->create()) {
		Destroy(result);
	}
	return result;
}

bool LyricsBackdropRenderer::createPipelines(QRhiRenderTarget *rt) {
	const auto sprites = u":/shaders/karaoke_sprite.vert.qsb"_q;
	const auto picture = u":/shaders/karaoke_sprite.frag.qsb"_q;
	const auto plates = u":/shaders/karaoke_glass.vert.qsb"_q;
	const auto glass = u":/shaders/karaoke_glass.frag.qsb"_q;
	const auto one = _between.bindings;
	const auto two = _snapshots[0].glass;
	const auto pass = rt->renderPassDescriptor();
	_main.sprite = createPipeline(sprites, picture, false, true, one, pass);
	_main.glass = createPipeline(plates, glass, true, true, two, pass);
	_small.sprite = createPipeline(sprites, picture, false, true, one, _smallPass);
	_small.glass = createPipeline(plates, glass, true, true, two, _smallPass);
	_blur = createPipeline(sprites, u":/shaders/karaoke_blur.frag.qsb"_q, false, false, one, _smallPass);
	return _main.sprite && _main.glass && _small.sprite && _small.glass && _blur;
}

bool LyricsBackdropRenderer::fillBuffer(
		QRhiBuffer *&buffer,
		const void *data,
		int size,
		QRhiResourceUpdateBatch *updates) {
	if (size <= 0) {
		return true;
	}
	if (!buffer || int(buffer->size()) < size) {
		if (buffer) {
			buffer->deleteLater();
		}
		buffer = _rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, size * 2);
		if (!buffer->create()) {
			return false;
		}
	}
	updates->updateDynamicBuffer(buffer, 0, size, data);
	return true;
}

bool LyricsBackdropRenderer::storeTextures(KaraokeFrame &frame, QRhiResourceUpdateBatch *updates) {
	const auto store = [&](Stored &stored, QSize size) {
		stored.texture = _rhi->newTexture(QRhiTexture::BGRA8, size);
		stored.bindings = stored.texture->create()
			? createBindings({ stored.texture }, kDrawSlot)
			: nullptr;
		if (!stored.bindings) {
			Destroy(stored.texture);
			return false;
		}
		return true;
	};
	const auto sheetFresh = !_sheet.texture;
	if (sheetFresh && !store(_sheet, frame.sheet.size())) {
		return false;
	}
	const auto from = sheetFresh ? 0 : frame.sheetFrom;
	if (from < frame.sheetRows) {
		auto part = QRhiTextureSubresourceUploadDescription(frame.sheet);
		part.setSourceTopLeft(QPoint(0, from));
		part.setSourceSize(QSize(frame.sheet.width(), frame.sheetRows - from));
		part.setDestinationTopLeft(QPoint(0, from));
		updates->uploadTexture(_sheet.texture, QRhiTextureUploadDescription({ 0, 0, part }));
	}
	auto missing = std::vector<const KaraokeFrame::Texture*>();
	for (const auto &texture : frame.textures) {
		const auto i = _stored.find(texture.key);
		if (i != end(_stored)) {
			i->second.used = _frame;
		} else {
			missing.push_back(&texture);
		}
	}
	for (const auto texture : missing) {
		const auto image = Prepared(texture->image);
		const auto same = std::ranges::find_if(_stored, [&](const auto &pair) {
			return pair.second.used < _frame && pair.second.texture->pixelSize() == image.size();
		});
		auto stored = Stored();
		if (same != end(_stored)) {
			stored = same->second;
			_stored.erase(same);
		} else if (!store(stored, image.size())) {
			return false;
		}
		stored.used = _frame;
		updates->uploadTexture(stored.texture, image);
		_stored.emplace(texture->key, stored);
	}
	if (_frame % kKeepFrames == 0) {
		std::erase_if(_stored, [&](const auto &pair) {
			if (pair.second.used > _frame - kKeepFrames) {
				return false;
			}
			pair.second.bindings->deleteLater();
			pair.second.texture->deleteLater();
			return true;
		});
	}
	_frameBindings.clear();
	for (const auto &texture : frame.textures) {
		_frameBindings.push_back(_stored[texture.key].bindings);
	}
	return true;
}

void LyricsBackdropRenderer::draw(
		QRhiCommandBuffer *cb,
		const KaraokeFrame &frame,
		int count,
		QSize size,
		const Pipelines &pipelines) {
	auto current = (QRhiGraphicsPipeline*)nullptr;
	for (auto i = 0; i != count; ++i) {
		const auto &draw = frame.draws[i];
		const auto glass = (draw.texture == KaraokeFrame::kGlass);
		const auto pipeline = glass ? pipelines.glass : pipelines.sprite;
		if (current != pipeline) {
			current = pipeline;
			cb->setGraphicsPipeline(pipeline);
			cb->setViewport({ 0, 0, float(size.width()), float(size.height()) });
		}
		cb->setShaderResources(glass
			? _snapshots[std::min(draw.snapshot, kSnapshots - 1)].glass
			: (draw.texture == KaraokeFrame::kSheet)
			? _sheet.bindings
			: _frameBindings[draw.texture]);
		const QRhiCommandBuffer::VertexInput input(glass ? _plates : _vertices, 0);
		cb->setVertexInput(0, 1, &input);
		cb->draw(draw.count, 1, draw.first);
	}
}

void LyricsBackdropRenderer::blur(QRhiCommandBuffer *cb, Target &from, Target &to, int quad) {
	const auto size = to.texture->pixelSize();
	cb->beginPass(to.target, QColor(0, 0, 0), { 1.0f, 0 });
	cb->setGraphicsPipeline(_blur);
	cb->setViewport({ 0, 0, float(size.width()), float(size.height()) });
	cb->setShaderResources(from.bindings);
	const QRhiCommandBuffer::VertexInput input(_vertices, 0);
	cb->setVertexInput(0, 1, &input);
	cb->draw(6, 1, quad);
	cb->endPass();
}

void LyricsBackdropRenderer::render(
		QRhi *rhi,
		QRhiRenderTarget *rt,
		QRhiCommandBuffer *cb) {
	if (!rhi || rhi->isDeviceLost() || !rt || !cb) {
		return;
	}
	initialize(rhi, rt, cb);
	if (!_initialized) {
		return;
	}
	const auto background = QColor(8, 8, 12);
	const auto frame = _record ? _record() : nullptr;
	if (!frame || frame->size.isEmpty()) {
		cb->beginPass(rt, background, { 1.0f, 0 });
		cb->endPass();
		return;
	}
	++_frame;
	if (_targetsFor != rt->pixelSize() && !createTargets(rt->pixelSize())) {
		fail("targets");
		return;
	}
	const auto quad = int(frame->vertices.size());
	const auto w = float(frame->size.width()), h = float(frame->size.height());
	for (const auto &[x, y] : { std::pair(0.f, 0.f), { 1.f, 0.f }, { 1.f, 1.f }, { 0.f, 0.f }, { 1.f, 1.f }, { 0.f, 1.f } }) {
		frame->vertices.push_back({ x * w, y * h, x, y });
	}
	auto updates = rhi->nextResourceUpdateBatch();
	if (!fillBuffer(_vertices, frame->vertices.data(), int(frame->vertices.size() * sizeof(KaraokeFrame::Vertex)), updates)
		|| !fillBuffer(_plates, frame->plates.data(), int(frame->plates.size() * sizeof(KaraokeFrame::GlassVertex)), updates)
		|| !storeTextures(*frame, updates)) {
		updates->release();
		fail("frame");
		return;
	}
	const auto small = _between.texture->pixelSize();
	auto uniforms = Uniforms{ .viewport = { w, h } };
	uniforms.flipY = rhi->isYUpInNDC() ? 1.f : -1.f;
	uniforms.flipTexture = rhi->isYUpInFramebuffer() ? 1.f : 0.f;
	// The blur runs twice, and two runs add up as the root of two.
	uniforms.blur[2] = float(std::max(frame->blur / kBlurShrink / std::sqrt(2.), 0.3));
	for (auto slot = 0; slot != kUniformSlots; ++slot) {
		uniforms.blur[0] = (slot == kAcrossSlot) ? (1.f / small.width()) : 0.f;
		uniforms.blur[1] = (slot == kDownSlot) ? (1.f / small.height()) : 0.f;
		updates->updateDynamicBuffer(_uniforms, slot * _uniformStep, sizeof(Uniforms), &uniforms);
	}
	const auto count = int(frame->draws.size());
	const auto snapshots = frame->plates.empty() ? 0 : std::min(int(frame->snapshots.size()), kSnapshots);
	for (auto i = 0; i != snapshots; ++i) {
		auto &snapshot = _snapshots[i];
		cb->beginPass(snapshot.scene.target, background, { 1.0f, 0 }, std::exchange(updates, nullptr));
		draw(cb, *frame, frame->snapshots[i], snapshot.scene.texture->pixelSize(), _small);
		cb->endPass();
		blur(cb, snapshot.scene, _between, quad);
		blur(cb, _between, snapshot.blurred, quad);
		blur(cb, snapshot.blurred, _between, quad);
		blur(cb, _between, snapshot.blurred, quad);
	}
	cb->beginPass(rt, background, { 1.0f, 0 }, updates);
	draw(cb, *frame, count, rt->pixelSize(), _main);
	cb->endPass();
	// WHY: a picture still shared with the frame is copied as a whole by the next painting on it.
	frame->textures.clear();
}

void LyricsBackdropRenderer::releaseResources() {
	Destroy(_main.sprite);
	Destroy(_main.glass);
	Destroy(_small.sprite);
	Destroy(_small.glass);
	Destroy(_blur);
	destroyTargets();
	Destroy(_smallPass);
	for (auto &[key, stored] : _stored) {
		Destroy(stored.bindings);
		Destroy(stored.texture);
	}
	_stored.clear();
	Destroy(_sheet.bindings);
	Destroy(_sheet.texture);
	Destroy(_sampler);
	Destroy(_uniforms);
	Destroy(_plates);
	Destroy(_vertices);
	// Qt calls this before it destroys the device, so the pointer never dangles.
	_rhi = nullptr;
	_rt = nullptr;
	_initialized = false;
}

std::unique_ptr<LyricsBackdrop> LyricsBackdrop::Create(
		QWidget *parent,
		Fn<KaraokeFrame*()> record,
		bool anyAdapter) {
	if (!Ui::GL::WidgetsRhiSupported()) {
		return nullptr;
	}
	auto renderer = std::make_unique<LyricsBackdropRenderer>(std::move(record), anyAdapter);
	const auto raw = renderer.get();
	auto surface = Ui::GL::CreateSurfaceRhi(parent, std::move(renderer));
	if (!surface) {
		return nullptr;
	}
	// WHY: Qt reports a device it could not create only through this signal.
	if (const auto widget = dynamic_cast<QRhiWidget*>(surface->rpWidget())) {
		QObject::connect(widget, &QRhiWidget::renderFailed, widget, [=] {
			raw->fail("device");
		});
	}
	auto result = std::unique_ptr<LyricsBackdrop>(new LyricsBackdrop());
	result->_surface = std::move(surface);
	result->_renderer = raw;
	return result;
}

bool LyricsBackdrop::failed() const {
	if (_renderer->failed()) {
		return true;
	}
	// WHY: the surface skips rendering on a lost device, which would leave its area black.
	if (_renderer->deviceLost()) {
		_renderer->fail("device lost");
		return true;
	}
	return false;
}

} // namespace WhiteUi

#else // Qt >= 6.7 && !DESKTOP_APP_DISABLE_PRIVATE_QT_API

namespace WhiteUi {

std::unique_ptr<LyricsBackdrop> LyricsBackdrop::Create(
		QWidget *parent,
		Fn<KaraokeFrame*()> record,
		bool anyAdapter) {
	return nullptr;
}

bool LyricsBackdrop::failed() const {
	return true;
}

} // namespace WhiteUi

#endif // Qt >= 6.7 && !DESKTOP_APP_DISABLE_PRIVATE_QT_API

namespace WhiteUi {

LyricsBackdrop::LyricsBackdrop() = default;

LyricsBackdrop::~LyricsBackdrop() = default;

QWidget *LyricsBackdrop::widget() const {
	return _surface ? _surface->rpWidget() : nullptr;
}

} // namespace WhiteUi
