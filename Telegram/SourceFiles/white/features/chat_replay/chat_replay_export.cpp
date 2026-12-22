// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_export.h"

#include <QtCore/QFile>

#include <thread>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
} // extern "C"

namespace WhiteFeatures::ChatReplay {
namespace {

constexpr auto kMostThreads = 4;

struct Deleter {
	void operator()(AVCodecContext *value) const {
		avcodec_free_context(&value);
	}
	void operator()(AVFrame *value) const {
		av_frame_free(&value);
	}
	void operator()(AVPacket *value) const {
		av_packet_free(&value);
	}
	void operator()(SwsContext *value) const {
		sws_freeContext(value);
	}
	void operator()(SwrContext *value) const {
		swr_free(&value);
	}
	void operator()(AVFormatContext *value) const {
		if (value->pb) {
			avio_closep(&value->pb);
		}
		avformat_free_context(value);
	}
};

template <typename Type>
using Owned = std::unique_ptr<Type, Deleter>;

[[nodiscard]] QString Error(const char *what, int code) {
	char buffer[AV_ERROR_MAX_STRING_SIZE] = { 0 };
	av_strerror(code, buffer, sizeof(buffer));
	return QString::fromUtf8(what)
		+ QString::fromUtf8(": ")
		+ QString::fromUtf8(buffer);
}

[[nodiscard]] const AVCodec *FindEncoder() {
	const auto open = avcodec_find_encoder_by_name("libopenh264");
	return open ? open : avcodec_find_encoder(AV_CODEC_ID_H264);
}

// Takes what the encoder has ready into the file, a null frame ends it.
[[nodiscard]] QString Drain(
		not_null<AVFormatContext*> format,
		not_null<AVCodecContext*> context,
		not_null<AVStream*> stream,
		not_null<AVPacket*> packet,
		AVFrame *input) {
	auto code = avcodec_send_frame(context, input);
	if (code < 0) {
		return Error("avcodec_send_frame", code);
	}
	while (true) {
		code = avcodec_receive_packet(context, packet);
		if (code == AVERROR(EAGAIN) || code == AVERROR_EOF) {
			return QString();
		} else if (code < 0) {
			return Error("avcodec_receive_packet", code);
		}
		av_packet_rescale_ts(packet, context->time_base, stream->time_base);
		packet->stream_index = stream->index;
		code = av_interleaved_write_frame(format, packet);
		if (code < 0) {
			return Error("av_write_frame", code);
		}
	}
}

// The second stream of the file, AAC.
class SoundTrack final {
public:
	explicit SoundTrack(const EncodeArgs &args);

	[[nodiscard]] QString open(not_null<AVFormatContext*> format);
	// Writes the sound up to this moment, the rest of it at the end.
	[[nodiscard]] QString write(
		not_null<AVFormatContext*> format,
		not_null<AVPacket*> packet,
		crl::time till,
		bool last);

private:
	const EncodeArgs &_args;
	Owned<AVCodecContext> _context;
	Owned<SwrContext> _convert;
	Owned<AVFrame> _frame;
	AVStream *_stream = nullptr;
	int64 _written = 0;

};

SoundTrack::SoundTrack(const EncodeArgs &args) : _args(args) {
}

QString SoundTrack::open(not_null<AVFormatContext*> format) {
	const auto codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
	if (!codec) {
		return QString::fromUtf8("No AAC encoder.");
	}
	_stream = avformat_new_stream(format, nullptr);
	_context.reset(avcodec_alloc_context3(codec));
	_frame.reset(av_frame_alloc());
	if (!_stream || !_context || !_frame) {
		return Error("avformat_new_stream", AVERROR(ENOMEM));
	}
	const auto stereo = AVChannelLayout(AV_CHANNEL_LAYOUT_STEREO);
	_context->sample_fmt = AV_SAMPLE_FMT_FLTP;
	_context->sample_rate = _args.soundRate;
	_context->ch_layout = stereo;
	_context->bit_rate = 192'000;
	_context->time_base = AVRational{ 1, _args.soundRate };
	if (format->oformat->flags & AVFMT_GLOBALHEADER) {
		_context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	auto code = avcodec_open2(_context.get(), codec, nullptr);
	if (code < 0) {
		return Error("avcodec_open2", code);
	}
	code = avcodec_parameters_from_context(
		_stream->codecpar,
		_context.get());
	if (code < 0) {
		return Error("avcodec_parameters_from_context", code);
	}
	_stream->time_base = _context->time_base;
	auto convert = (SwrContext*)nullptr;
	code = swr_alloc_set_opts2(
		&convert,
		&stereo,
		AV_SAMPLE_FMT_FLTP,
		_args.soundRate,
		&stereo,
		AV_SAMPLE_FMT_S16,
		_args.soundRate,
		0,
		nullptr);
	_convert.reset(convert);
	if (code < 0 || swr_init(_convert.get()) < 0) {
		return Error("swr_init", code);
	}
	_frame->format = _context->sample_fmt;
	_frame->ch_layout = stereo;
	_frame->sample_rate = _args.soundRate;
	_frame->nb_samples = _context->frame_size;
	code = av_frame_get_buffer(_frame.get(), 0);
	return (code < 0) ? Error("av_frame_get_buffer", code) : QString();
}

QString SoundTrack::write(
		not_null<AVFormatContext*> format,
		not_null<AVPacket*> packet,
		crl::time till,
		bool last) {
	const auto total = int64(_args.sound.size() / 2);
	const auto size = _context->frame_size;
	const auto wanted = till * _args.soundRate / 1000;
	while (_written < total && (last || _written < wanted)) {
		auto code = av_frame_make_writable(_frame.get());
		if (code < 0) {
			return Error("av_frame_make_writable", code);
		}
		// Only the last frame of a stream may be shorter.
		_frame->nb_samples = int(std::min(int64(size), total - _written));
		const auto from = _args.sound.data() + _written * 2;
		const uint8_t *input[] = {
			reinterpret_cast<const uint8_t*>(from),
		};
		code = swr_convert(
			_convert.get(),
			_frame->data,
			_frame->nb_samples,
			input,
			_frame->nb_samples);
		if (code < 0) {
			return Error("swr_convert", code);
		}
		_frame->pts = _written;
		_written += _frame->nb_samples;
		const auto error = Drain(
			format,
			_context.get(),
			_stream,
			packet,
			_frame.get());
		if (!error.isEmpty()) {
			return error;
		}
	}
	return last
		? Drain(format, _context.get(), _stream, packet, nullptr)
		: QString();
}

QString Run(const EncodeArgs &args, bool &cancelled) {
	const auto width = args.size.width();
	const auto height = args.size.height();
	const auto path = args.path.toUtf8();
	auto raw = (AVFormatContext*)nullptr;

	// The name lets +faststart reopen the file to move the index forward.
	auto code = avformat_alloc_output_context2(
		&raw,
		nullptr,
		"mp4",
		path.constData());
	if (code < 0 || !raw) {
		return Error("avformat_alloc_output_context2", code);
	}
	const auto format = Owned<AVFormatContext>(raw);
	const auto codec = FindEncoder();
	if (!codec) {
		return QString::fromUtf8("No H.264 encoder.");
	}
	const auto stream = avformat_new_stream(format.get(), nullptr);
	const auto context = Owned<AVCodecContext>(
		avcodec_alloc_context3(codec));
	if (!stream || !context) {
		return Error("avformat_new_stream", AVERROR(ENOMEM));
	}
	context->width = width;
	context->height = height;
	context->time_base = AVRational{ 1, args.fps };
	context->framerate = AVRational{ args.fps, 1 };
	context->pix_fmt = AV_PIX_FMT_YUV420P;
	context->bit_rate = int64(width) * height * 4;
	context->gop_size = args.fps * 2;
	context->thread_count = std::clamp(
		int(std::thread::hardware_concurrency()) / 2,
		1,
		kMostThreads);
	context->slices = context->thread_count;
	// What sws_scale makes, players take HD for BT.709 without it.
	context->colorspace = AVCOL_SPC_SMPTE170M;
	context->color_range = AVCOL_RANGE_MPEG;
	if (format->oformat->flags & AVFMT_GLOBALHEADER) {
		context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	code = avcodec_open2(context.get(), codec, nullptr);
	if (code < 0) {
		return Error("avcodec_open2", code);
	}
	code = avcodec_parameters_from_context(
		stream->codecpar,
		context.get());
	if (code < 0) {
		return Error("avcodec_parameters_from_context", code);
	}
	stream->time_base = context->time_base;
	auto sound = std::optional<SoundTrack>();
	if (!args.sound.empty()) {
		sound.emplace(args);
		if (auto error = sound->open(format.get()); !error.isEmpty()) {
			return error;
		}
	}

	code = avio_open(&format->pb, path.constData(), AVIO_FLAG_WRITE);
	if (code < 0) {
		return Error("avio_open", code);
	}
	auto options = (AVDictionary*)nullptr;
	av_dict_set(&options, "movflags", "+faststart", 0);
	code = avformat_write_header(format.get(), &options);
	av_dict_free(&options);
	if (code < 0) {
		return Error("avformat_write_header", code);
	}

	const auto frame = Owned<AVFrame>(av_frame_alloc());
	const auto packet = Owned<AVPacket>(av_packet_alloc());
	const auto scale = Owned<SwsContext>(sws_getContext(
		width,
		height,
		AV_PIX_FMT_BGRA,
		width,
		height,
		AV_PIX_FMT_YUV420P,
		SWS_BICUBIC,
		nullptr,
		nullptr,
		nullptr));
	if (!frame || !packet || !scale) {
		return Error("av_frame_alloc", AVERROR(ENOMEM));
	}
	frame->format = context->pix_fmt;
	frame->width = width;
	frame->height = height;
	code = av_frame_get_buffer(frame.get(), 0);
	if (code < 0) {
		return Error("av_frame_get_buffer", code);
	}

	const auto drain = [&](AVFrame *input) {
		return Drain(
			format.get(),
			context.get(),
			stream,
			packet.get(),
			input);
	};

	// Little-endian ARGB32 is BGRA in memory.
	auto image = QImage(args.size, QImage::Format_ARGB32_Premultiplied);
	const auto frames = std::max(
		(args.duration * args.fps + 999) / 1000,
		crl::time(1));
	for (auto index = crl::time(0); index != frames; ++index) {
		const auto now = index * 1000 / args.fps;
		if (sound) {
			const auto file = format.get();
			auto error = sound->write(file, packet.get(), now, false);
			if (!error.isEmpty()) {
				return error;
			}
		}
		args.paint(image, now);
		code = av_frame_make_writable(frame.get());
		if (code < 0) {
			return Error("av_frame_make_writable", code);
		}
		const uint8_t *planes[] = { image.constBits() };
		const int strides[] = { int(image.bytesPerLine()) };
		sws_scale(
			scale.get(),
			planes,
			strides,
			0,
			height,
			frame->data,
			frame->linesize);
		frame->pts = index;
		if (auto error = drain(frame.get()); !error.isEmpty()) {
			return error;
		} else if (!args.progress(float(index + 1) / frames)) {
			cancelled = true;
			return QString();
		}
	}
	if (auto error = drain(nullptr); !error.isEmpty()) {
		return error;
	}
	if (sound) {
		auto error = sound->write(format.get(), packet.get(), 0, true);
		if (!error.isEmpty()) {
			return error;
		}
	}
	code = av_write_trailer(format.get());
	return (code < 0) ? Error("av_write_trailer", code) : QString();
}

} // namespace

Encoded Encode(const EncodeArgs &args) {
	auto result = Encoded();
	result.error = Run(args, result.cancelled);
	result.done = result.error.isEmpty() && !result.cancelled;
	if (!result.done) {
		QFile::remove(args.path);
	}
	return result;
}

} // namespace WhiteFeatures::ChatReplay
