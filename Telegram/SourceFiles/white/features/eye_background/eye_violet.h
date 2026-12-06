// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/eye_background/eye_audio.h"

namespace WhiteFeatures::EyeBackground {

// The crimson ramp from dark to bright, then the digits of the violet eye.
inline constexpr char kGlyphSet[] = " .`':;~-=+*?/|\\!()[]tfjrxnvcz#%M@W&8$"
	"0123456789";
inline constexpr auto kGlyphSetSize = int(sizeof(kGlyphSet)) - 1;

// A small framed label drawn over the cells.
struct Tag {
	QString text;
	QPoint cell;
	bool alert = false;
};

// The second background: an eye that follows the music and breaks open.
class Violet final {
public:
	struct Step {
		crl::time now = 0;
		float dt = 0.;
		QPointF look;
		Sound sound;
		bool music = false;
		bool blink = false;
		float pulse = 0.;
		QString track;
	};

	// `cell` and `half` (half of the picture) are in eye units.
	void resize(int columns, int rows, QSizeF cell, QSizeF half);

	// False when the picture stays as it is.
	[[nodiscard]] bool advance(const Step &step);

	// Glyph index in the top byte, then the color; 0 is an empty cell.
	[[nodiscard]] uint32 ink(int column, int row) const;

	[[nodiscard]] QRect live() const;
	[[nodiscard]] std::vector<Tag> tags() const;
	[[nodiscard]] float glitch() const {
		return _glitch;
	}
	[[nodiscard]] bool busy() const {
		return _busy;
	}

private:
	struct Shard {
		float x = 0.;
		float y = 0.;
		float turnCos = 1.;
		float turnSin = 0.;
		float scale = 1.;
		float wide = 1.;
	};
	struct Look {
		float lid = 0.84f;
		float gazeX = 0.;
		float gazeY = 0.;
		float pupil = 0.3f;
		float zoom = 1.;
		float glow = 0.9f;
		float shine = 0.;
		float level = 0.;
		uint32 sparkle = 0;

		friend bool operator==(const Look&, const Look&) = default;
	};

	[[nodiscard]] uint32 eye(float x, float y, uint32 seed) const;
	[[nodiscard]] uint32 eyeball(
		float tx,
		float ty,
		float upper,
		uint32 seed) const;
	[[nodiscard]] uint32 inside(int column, int row, uint32 seed) const;
	[[nodiscard]] uint32 spire(
		float u,
		float v,
		uint32 seed,
		float light) const;
	[[nodiscard]] uint32 shard(float x, float y, uint32 seed) const;

	int _columns = 1;
	int _rows = 1;
	float _cellWidth = 1.;
	float _cellHeight = 1.;
	float _halfWidth = 1.;
	float _halfHeight = 1.;
	float _reach = 1.;

	bool _music = false;
	bool _asleep = false;
	bool _inside = false;
	bool _full = false;
	bool _busy = false;
	float _hole = 0.;
	float _open = 0.84f;
	float _gazeX = 0.;
	float _gazeY = 0.;
	float _pupil = 0.3f;
	float _level = 0.;
	float _bass = 0.;
	float _mid = 0.;
	float _high = 0.;
	float _slow = 0.;
	float _kick = 0.;
	float _glitch = 0.;
	float _clock = 0.;
	float _sparkle = 0.;
	float _flyColumn = 0.;
	float _flyRow = 0.;
	float _flyWing = 1.;
	std::array<Shard, 7> _shards;
	Look _shown;
	QString _track;
	crl::time _heardAt = 0;
	crl::time _loudAt = 0;
	crl::time _enteredAt = 0;
	crl::time _leftAt = 0;
	crl::time _blinkAt = 0;
	crl::time _blinkedAt = 0;

};

} // namespace WhiteFeatures::EyeBackground
