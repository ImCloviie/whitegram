// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/chat_replay/chat_replay_timeline.h"

#include <map>

namespace WhiteFeatures::EyeBackground {
class Violet;
} // namespace WhiteFeatures::EyeBackground

namespace WhiteFeatures::ChatReplay {

struct Look {
	QString title;
	QImage avatar;
	bool group = false;
	bool history = true;
	bool hideNames = false;
	bool blurMedia = false;
	QString font;
	QString edited;
	QString deleted;
	QString typing;
	Fn<QString(int index)> member;
	Fn<QString(crl::time gap)> gap;
	Fn<QString(crl::time at)> date;
};

// One renderer for the player window and the video file.
class Painter final {
public:
	Painter(std::vector<Message> messages, Look look);
	~Painter();

	[[nodiscard]] crl::time duration() const;

	// The frame at `now`: 1080 logical pixels wide, any height.
	void paint(QImage &target, crl::time now);

private:
	struct Wrapped {
		std::vector<QString> lines;
		std::vector<float> widths;
		float width = 0.f;
	};
	struct Shape {
		Wrapped text;
		QString author;
		QSizeF media;
		QSizeF size;
		float textTop = 0.f;
		bool metaLine = false;
	};

	[[nodiscard]] Wrapped wrap(
		const QFont &font,
		const QString &text) const;
	[[nodiscard]] const Shape &shape(int message, int revision);
	[[nodiscard]] float height(const Item &item);
	[[nodiscard]] QString author(const Message &message) const;

	void paintEye(QPainter &p, crl::time now);
	void advanceEye(crl::time now);
	void renderEye();
	void paintGlass(
		QPainter &p,
		QImage &target,
		QRectF rect,
		float radius);
	void paintHeader(QPainter &p, QImage &target, const State &state);
	void paintBubble(QPainter &p, const Item &item, float top);
	void paintLines(
		QPainter &p,
		const Wrapped &text,
		QPointF origin,
		float alpha,
		float sweep) const;
	void paintTyping(QPainter &p, int message, float progress, float top);
	void paintChip(
		QPainter &p,
		QImage &target,
		const Item &item,
		float top);
	void paintFooter(QPainter &p, const State &state, float frame);

	const std::vector<Message> _messages;
	const Look _look;
	const Timeline _timeline;
	QFont _text;
	QFont _small;
	QFont _tag;
	QFont _name;
	QFont _mark;
	std::map<std::pair<int, int>, Shape> _shapes;
	std::map<int, QImage> _blurred;

	std::unique_ptr<EyeBackground::Violet> _violet;
	QImage _atlas;
	QImage _eye;
	std::vector<uint32> _inks;
	QSize _cell;
	int _columns = 0;
	int _rows = 0;
	crl::time _eyeAt = -1;
	float _scale = 0.f;
	float _frameHeight = 0.f;

};

} // namespace WhiteFeatures::ChatReplay
