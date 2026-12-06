/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/lyrics_backdrop_gpu.h"

#include "ui/gl/gl_surface.h"
#include "ui/rp_widget.h"

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API

#include "ui/rhi/rhi_image.h"
#include "ui/rhi/rhi_renderer.h"
#include "ui/rhi/rhi_shader.h"
#include "logs.h"

#include <rhi/qrhi.h>

#include <array>

namespace WhiteUi {
namespace {

// Background, light, tint, glow: the order the painter draws them in.
constexpr auto kLayers = 4;
constexpr auto kTintLayer = 2;
constexpr auto kUniformSlot = 256;

// The block of pip_controls.vert and pip_controls.frag, which draw a texture times an opacity.
struct LayerUniforms {
	float viewport[2];
	float opacity = 0.;
	float flipY = 0.;
	float overOpacity = 0.;
	float pad[3];
};
static_assert(sizeof(LayerUniforms) % 16 == 0);

// A quad over the whole target: position with Y up, texture point, and the second texture point that shader wants.
constexpr float kQuad[] = {
	0.f, 1.f, 0.f, 0.f, 0.f, 0.f,
	1.f, 1.f, 1.f, 0.f, 1.f, 0.f,
	0.f, 0.f, 0.f, 1.f, 0.f, 1.f,
	1.f, 0.f, 1.f, 1.f, 1.f, 1.f,
};

[[nodiscard]] QImage Prepared(QImage image) {
	const auto ready = image.isNull()
		|| (image.format() == QImage::Format_RGB32)
		|| (image.format() == QImage::Format_ARGB32_Premultiplied);
	return ready ? image : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

} // namespace

class LyricsBackdropRenderer final
	: public Ui::GL::Renderer
	, public Ui::Rhi::Renderer {
public:
	explicit LyricsBackdropRenderer(Fn<LyricsBackdropState()> state);
	~LyricsBackdropRenderer();

	void setImages(QImage background, QImage light, QImage glow);
	[[nodiscard]] bool failed() const;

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
	[[nodiscard]] bool createPipeline(QRhiRenderTarget *rt);
	void pushSources();
	void fail(const char *step);

	const Fn<LyricsBackdropState()> _state;
	std::array<QImage, kLayers> _sources;
	std::array<Ui::Rhi::Image, kLayers> _images;
	QColor _tint;

	QRhi *_rhi = nullptr;
	QRhiRenderTarget *_rt = nullptr;
	QRhiBuffer *_vertexBuffer = nullptr;
	QRhiBuffer *_uniformBuffer = nullptr;
	QRhiSampler *_sampler = nullptr;
	QRhiTexture *_placeholder = nullptr;
	QRhiShaderResourceBindings *_layoutBindings = nullptr;
	std::array<QRhiShaderResourceBindings*, kLayers> _bindings = { {} };
	QRhiGraphicsPipeline *_pipeline = nullptr;

	bool _initialized = false;
	bool _failed = false;

};

LyricsBackdropRenderer::LyricsBackdropRenderer(Fn<LyricsBackdropState()> state)
: _state(std::move(state)) {
}

LyricsBackdropRenderer::~LyricsBackdropRenderer() {
	releaseResources();
}

void LyricsBackdropRenderer::setImages(QImage background, QImage light, QImage glow) {
	_sources[0] = Prepared(std::move(background));
	_sources[1] = Prepared(std::move(light));
	_sources[3] = Prepared(std::move(glow));
	pushSources();
}

bool LyricsBackdropRenderer::failed() const {
	return _failed;
}

void LyricsBackdropRenderer::pushSources() {
	for (auto i = 0; i != kLayers; ++i) {
		if (i != kTintLayer) {
			_images[i].setImage(_sources[i]);
		}
	}
	// An invalid colour differs from every tint, so the next frame makes the tint texture again.
	_tint = QColor();
}

void LyricsBackdropRenderer::fail(const char *step) {
	LOG(("Karaoke GPU: %1 failed, the painter takes over.").arg(QString::fromLatin1(step)));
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
	_rhi = rhi;
	_rt = rt;
	_vertexBuffer = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, sizeof(kQuad));
	_uniformBuffer = rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, kLayers * kUniformSlot);
	_sampler = rhi->newSampler(
		QRhiSampler::Linear,
		QRhiSampler::Linear,
		QRhiSampler::None,
		QRhiSampler::ClampToEdge,
		QRhiSampler::ClampToEdge);
	_placeholder = rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
	if (!_vertexBuffer->create()
		|| !_uniformBuffer->create()
		|| !_sampler->create()
		|| !_placeholder->create()) {
		fail("buffers");
		return;
	} else if (!createPipeline(rt)) {
		fail("pipeline");
		return;
	}
	for (auto &bindings : _bindings) {
		bindings = rhi->newShaderResourceBindings();
	}
	// Textures went away with the old device or target, so the kept images are uploaded again.
	pushSources();
	_initialized = true;
	LOG(("Karaoke GPU: backdrop on %1.").arg(QString::fromLatin1(rhi->backendName())));
}

bool LyricsBackdropRenderer::createPipeline(QRhiRenderTarget *rt) {
	const auto vertex = Ui::Rhi::ShaderFromFile(u":/shaders/pip_controls.vert.qsb"_q);
	const auto fragment = Ui::Rhi::ShaderFromFile(u":/shaders/pip_controls.frag.qsb"_q);
	if (!vertex.isValid() || !fragment.isValid()) {
		return false;
	}
	_layoutBindings = _rhi->newShaderResourceBindings();
	_layoutBindings->setBindings({
		QRhiShaderResourceBinding::uniformBuffer(
			0,
			QRhiShaderResourceBinding::VertexStage
				| QRhiShaderResourceBinding::FragmentStage,
			_uniformBuffer),
		QRhiShaderResourceBinding::sampledTexture(
			1,
			QRhiShaderResourceBinding::FragmentStage,
			_placeholder,
			_sampler),
	});
	if (!_layoutBindings->create()) {
		return false;
	}
	_pipeline = _rhi->newGraphicsPipeline();
	_pipeline->setShaderStages({
		{ QRhiShaderStage::Vertex, vertex },
		{ QRhiShaderStage::Fragment, fragment },
	});
	QRhiVertexInputLayout layout;
	layout.setBindings({
		{ quint32(6 * sizeof(float)) },
	});
	layout.setAttributes({
		{ 0, 0, QRhiVertexInputAttribute::Float2, 0 },
		{ 0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float) },
		{ 0, 2, QRhiVertexInputAttribute::Float2, 4 * sizeof(float) },
	});
	_pipeline->setVertexInputLayout(layout);
	// Images are premultiplied, like everything the painter draws.
	QRhiGraphicsPipeline::TargetBlend blend;
	blend.enable = true;
	blend.srcColor = QRhiGraphicsPipeline::One;
	blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
	blend.srcAlpha = QRhiGraphicsPipeline::One;
	blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
	_pipeline->setTargetBlends({ blend });
	_pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
	_pipeline->setShaderResourceBindings(_layoutBindings);
	_pipeline->setRenderPassDescriptor(rt->renderPassDescriptor());
	return _pipeline->create();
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
	const auto state = _state ? _state() : LyricsBackdropState();
	if (state.tint != _tint) {
		_tint = state.tint;
		auto pixel = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
		pixel.fill(_tint);
		_images[kTintLayer].setImage(std::move(pixel));
	}
	const float opacity[kLayers] = {
		1.f,
		float(state.light),
		(_tint.alpha() > 0) ? 1.f : 0.f,
		float(state.glow),
	};
	const auto flipY = rhi->isYUpInNDC() ? 1.f : -1.f;
	auto draws = std::array<QRhiShaderResourceBindings*, kLayers>{ {} };
	auto count = 0;
	auto updates = rhi->nextResourceUpdateBatch();
	updates->updateDynamicBuffer(_vertexBuffer, 0, sizeof(kQuad), kQuad);
	for (auto i = 0; i != kLayers; ++i) {
		if (opacity[i] <= 0.f) {
			continue;
		}
		_images[i].upload(rhi, updates);
		const auto texture = _images[i].texture();
		if (!texture) {
			continue;
		}
		auto uniforms = LayerUniforms();
		uniforms.viewport[0] = 1.f;
		uniforms.viewport[1] = 1.f;
		uniforms.opacity = opacity[i];
		uniforms.flipY = flipY;
		const auto offset = quint32(i * kUniformSlot);
		updates->updateDynamicBuffer(_uniformBuffer, offset, sizeof(LayerUniforms), &uniforms);
		const auto bindings = _bindings[i];
		bindings->setBindings({
			QRhiShaderResourceBinding::uniformBuffer(
				0,
				QRhiShaderResourceBinding::VertexStage
					| QRhiShaderResourceBinding::FragmentStage,
				_uniformBuffer,
				offset,
				sizeof(LayerUniforms)),
			QRhiShaderResourceBinding::sampledTexture(
				1,
				QRhiShaderResourceBinding::FragmentStage,
				texture,
				_sampler),
		});
		if (!bindings->create()) {
			updates->release();
			fail("bindings");
			return;
		}
		draws[count++] = bindings;
	}
	const auto size = rt->pixelSize();
	cb->beginPass(rt, QColor(8, 8, 12), { 1.0f, 0 }, updates);
	for (auto i = 0; i != count; ++i) {
		cb->setGraphicsPipeline(_pipeline);
		cb->setShaderResources(draws[i]);
		cb->setViewport({ 0, 0, float(size.width()), float(size.height()) });
		const QRhiCommandBuffer::VertexInput input(_vertexBuffer, 0);
		cb->setVertexInput(0, 1, &input);
		cb->draw(4);
	}
	cb->endPass();
}

void LyricsBackdropRenderer::releaseResources() {
	for (auto &image : _images) {
		image.destroy();
	}
	delete _pipeline;
	_pipeline = nullptr;
	for (auto &bindings : _bindings) {
		delete bindings;
		bindings = nullptr;
	}
	delete _layoutBindings;
	_layoutBindings = nullptr;
	delete _placeholder;
	_placeholder = nullptr;
	delete _sampler;
	_sampler = nullptr;
	delete _uniformBuffer;
	_uniformBuffer = nullptr;
	delete _vertexBuffer;
	_vertexBuffer = nullptr;
	_initialized = false;
}

std::unique_ptr<LyricsBackdrop> LyricsBackdrop::Create(
		QWidget *parent,
		Fn<LyricsBackdropState()> state) {
	if (!Ui::GL::WidgetsRhiSupported()) {
		return nullptr;
	}
	auto renderer = std::make_unique<LyricsBackdropRenderer>(std::move(state));
	const auto raw = renderer.get();
	auto surface = Ui::GL::CreateSurfaceRhi(parent, std::move(renderer));
	if (!surface) {
		return nullptr;
	}
	auto result = std::unique_ptr<LyricsBackdrop>(new LyricsBackdrop());
	result->_surface = std::move(surface);
	result->_renderer = raw;
	return result;
}

void LyricsBackdrop::setImages(QImage background, QImage light, QImage glow) {
	_renderer->setImages(std::move(background), std::move(light), std::move(glow));
}

bool LyricsBackdrop::failed() const {
	return _renderer->failed();
}

} // namespace WhiteUi

#else // Qt >= 6.7 && !DESKTOP_APP_DISABLE_PRIVATE_QT_API

namespace WhiteUi {

std::unique_ptr<LyricsBackdrop> LyricsBackdrop::Create(
		QWidget *parent,
		Fn<LyricsBackdropState()> state) {
	return nullptr;
}

void LyricsBackdrop::setImages(QImage background, QImage light, QImage glow) {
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
