// This is the source code of Whitegram for Desktop.
//
// Copyright @Whitegram, 2026
#pragma once

#include <QtCore/QRectF>
#include <QtGui/QColor>

class QPainter;

namespace WhiteUi {

enum class KaraokeIcon {
	Heart,
	Moon,
	Bed,
	Cloud,
	Rain,
	Snow,
	Sun,
	Sunrise,
	Clock,
	Alarm,
	Stopwatch,
	Hourglass,
	Calendar,
	Message,
	People,
	Battery,
	Crown,
	Face,
	Mic,
	Equalizer,
	Metronome,
	Rings,
	Steps,
	Target,
	Block,
	Hash,
	Route,
	Infinity,
	Pin,
	Compass,
	Search,
	Phone,
	Dots,
	Card,
	Gauge,
	Thermometer,
	Lock,
	Pencil,
	List,
	Flame,
	Star,
	Wave,
	Ghost,
	Drop,
	Pill,
	Radar,
	Camera,
	Music,
	Chart,
	BrokenHeart,
	Bolt,
	Eye,
	Check,
	Flower,
	Car,
	Key,
	Glass,
	Butterfly,
	Coffee,
	Envelope,
	Gift,
	Bulb,
	Dice,
	Rocket,
	Balloon,
	Skull,
	Chain,
	Cigarette,
	Diamond,
	Banknote,
	Count,
};

// WHY: drawn signs of one weight; glyphs of the same meaning come from several fallback fonts and never match.
void PaintKaraokeIcon(QPainter &p, KaraokeIcon icon, const QRectF &rect, QColor color);

} // namespace WhiteUi
