// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_export.h"

#include <QtCore/QFile>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
} // extern "C"

namespace WhiteFeatures::ChatReplay {
namespace {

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

	const auto drain = [&](AVFrame *input) -> QString {
		auto code = avcodec_send_frame(context.get(), input);
		if (code < 0) {
			return Error("avcodec_send_frame", code);
		}
		while (true) {
			const auto output = packet.get();
			code = avcodec_receive_packet(context.get(), output);
			if (code == AVERROR(EAGAIN) || code == AVERROR_EOF) {
				return QString();
			} else if (code < 0) {
				return Error("avcodec_receive_packet", code);
			}
			av_packet_rescale_ts(
				packet.get(),
				context->time_base,
				stream->time_base);
			packet->stream_index = stream->index;
			const auto file = format.get();
			code = av_interleaved_write_frame(file, output);
			if (code < 0) {
				return Error("av_write_frame", code);
			}
		}
	};

	// Little-endian ARGB32 is BGRA in memory.
	auto image = QImage(args.size, QImage::Format_ARGB32_Premultiplied);
	const auto frames = std::max(
		(args.duration * args.fps + 999) / 1000,
		crl::time(1));
	for (auto index = crl::time(0); index != frames; ++index) {
		args.paint(image, index * 1000 / args.fps);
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
