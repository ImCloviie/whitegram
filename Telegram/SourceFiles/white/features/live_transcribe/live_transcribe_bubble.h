// This file is part of Whitegram for Desktop.
#pragma once

#include "ui/effects/animations.h"
#include "ui/rp_widget.h"

#include <QtGui/QTextLayout>

namespace WhiteFeatures::LiveTranscribe {

struct Text;

// The words of a recording written out above the record bar as they are said.
class Bubble final : public Ui::RpWidget {
public:
	explicit Bubble(not_null<Ui::RpWidget*> parent);

	// The record bar's rect in the parent's coordinates.
	void setAnchor(QRect bar);
	void setText(const Text &text);
	void clear();

	[[nodiscard]] QString text() const {
		return _text;
	}
	[[nodiscard]] rpl::producer<> clicks() const {
		return _clicks.events();
	}

protected:
	void paintEvent(QPaintEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;

private:
	void relayout();

	QRect _anchor;
	QString _text;
	int _committed = 0;
	std::vector<crl::time> _born;
	QTextLayout _layout;
	int _lineHeight = 0;
	int _scroll = 0;
	crl::time _animateTill = 0;
	Ui::Animations::Basic _animation;
	Ui::Animations::Simple _showAnimation;
	rpl::event_stream<> _clicks;

};

} // namespace WhiteFeatures::LiveTranscribe
