//! The ASCII eye of the brand panel, in the manner of the client's window
//! background (eye_violet.cpp): what it looks like for a given `Look`.
//! Moving it over time is the window's job (ui.rs).

pub const COLUMNS: i32 = 36;
pub const ROWS: i32 = 13;

const LILAC: u32 = 0x9669E1;
const BRIGHT: u32 = 0xC8A8FF;
const WHITE: u32 = 0xF4F0FF;
const FAINT: u32 = 0x5B4A8A;

/// One character cell of the grid in the eye's own units.
const CELL_X: f32 = 3.2 / COLUMNS as f32;
const CELL_Y: f32 = 2.0 / ROWS as f32;

pub const PUPIL: f32 = 0.2;

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Look {
	/// 1 is open, 0 is closed.
	pub lid: f32,
	/// Where it looks, -1..1 each way.
	pub x: f32,
	pub y: f32,
	/// The radius of the pupil.
	pub pupil: f32,
	/// The lower lid rises into a pleased squint, 0..1.
	pub smile: f32,
	/// The step of the slow shimmer.
	pub breath: u32,
	/// A flash, 0..1.
	pub glow: f32,
}

impl Look {
	pub const REST: Look = Look { lid: 1.0, x: 0.0, y: 0.0, pupil: PUPIL, smile: 0.0, breath: 0, glow: 0.0 };

	/// The look as it is drawn. The iris moves by half cells and the lids
	/// by a quarter of a row, so two looks that draw the same compare
	/// equal and the grid does not tremble between them.
	pub fn snapped(self) -> Look {
		let snap = |value: f32, steps: f32| (value * steps).round() / steps;
		Look {
			lid: snap(self.lid.clamp(0.0, 1.0), 26.0),
			x: snap(self.x.clamp(-1.0, 1.0), 9.0),
			y: snap(self.y.clamp(-1.0, 1.0), 2.0),
			pupil: snap(self.pupil, 50.0),
			smile: snap(self.smile.clamp(0.0, 1.0), 13.0),
			breath: self.breath % 4,
			glow: snap(self.glow.clamp(0.0, 1.0), 6.0),
		}
	}
}

fn noise(a: i32, b: i32) -> u32 {
	let mut value = (a as u32).wrapping_mul(0x9E3779B1) ^ (b as u32).wrapping_mul(0x85EBCA77);
	value ^= value >> 15;
	value = value.wrapping_mul(0x2C1B3C6D);
	(value >> 16) & 0xFF
}

fn mix(from: u32, to: u32, part: f32) -> u32 {
	let channel = |shift: u32| {
		let (a, b) = ((from >> shift & 0xFF) as f32, (to >> shift & 0xFF) as f32);
		((a + (b - a) * part.clamp(0.0, 1.0)) as u32) << shift
	};
	channel(16) | channel(8) | channel(0)
}

/// (column, row, glyph, color) for every drawn cell.
pub fn cells(look: &Look) -> Vec<(i32, i32, u16, u32)> {
	let look = look.snapped();
	let mut cells = Vec::with_capacity(320);
	// The iris slides inside the almond; its texture travels with it.
	let (shift_x, shift_y) = (look.x * 4.5 * CELL_X, look.y * CELL_Y);
	let (grain_x, grain_y) = ((look.x * 4.5).round() as i32, look.y.round() as i32);
	// The glint sits up and left of the middle of the pupil, on a whole cell.
	let glint = (
		(((shift_x / 1.6 + 1.0) / 2.0 * COLUMNS as f32) - 0.5).round() as i32 - 1,
		(((shift_y - 0.06 + 1.0) / 2.0 * ROWS as f32) - 0.5).round() as i32 - 1,
	);
	// A barely seen drift of the violet, and the flash over it.
	let tint = [0.0, 0.1, 0.2, 0.1][look.breath as usize];
	let lit = |color: u32| mix(color, WHITE, look.glow * 0.6);
	for row in 0..ROWS {
		for column in 0..COLUMNS {
			let x = ((column as f32 + 0.5) / COLUMNS as f32 * 2.0 - 1.0) * 1.6;
			let y = (row as f32 + 0.5) / ROWS as f32 * 2.0 - 1.0;
			let span = 1.0 - (x / 1.55) * (x / 1.55);
			if span <= 0.0 {
				continue;
			}
			if look.lid < 0.08 {
				// Closed: one sagging lid line with lashes below it.
				let line = 0.1 + 0.12 * span;
				if (y - line).abs() < CELL_Y / 2.0 {
					cells.push((column, row, b'#' as u16, LILAC));
				} else if (y - line - CELL_Y).abs() < CELL_Y / 2.0 && column % 3 == 1 && span > 0.3 {
					cells.push((column, row, b'\'' as u16, FAINT));
				}
				continue;
			}
			// An almond: the upper lid arches higher than the lower one.
			// A pleased eye is a crescent: the corners sink, the lower lid
			// rises into an arch between them, the upper one comes down a little.
			// Not a parabola: its flat middle would draw as a straight bar.
			let sink = 0.5 * look.smile * (x.abs() / 1.55).powf(1.6);
			let top = (-0.86 * span.powf(0.8) * (1.0 - 0.35 * look.smile) + sink * (1.0 - span)) * look.lid;
			let bottom = (0.62 * span.powf(1.1) * (1.0 - look.smile) - 0.3 * look.smile + sink * 1.6) * look.lid;
			if y < top - 0.08 || y > bottom + 0.08 {
				continue;
			}
			let (dx, dy) = (x - shift_x, y + 0.06 - shift_y);
			let radius = (dx * dx + dy * dy).sqrt();
			// A thinner lower lid keeps the steps of the arch apart.
			let lid = y < top + 0.14 || y > bottom - 0.14 + 0.07 * look.smile;
			let (glyph, color) = if lid {
				(if y < (top + bottom) / 2.0 { b'@' } else { b'#' }, lit(LILAC))
			} else if (column, row) == glint {
				(b'.', WHITE)
			} else if radius < look.pupil {
				continue
			} else if radius < 0.5 {
				(b"8%@#"[noise(column - grain_x, row - grain_y) as usize % 4], lit(mix(BRIGHT, LILAC, tint)))
			} else if radius < 0.62 {
				(b'#', WHITE)
			} else if noise(column, row) < 150 {
				// The specks around the iris change a few at a time.
				let turn = (noise(column + look.breath as i32 * 37, row) < 48) as usize;
				(b".:.+"[(noise(row, column) as usize + turn) % 4], FAINT)
			} else {
				continue;
			};
			cells.push((column, row, glyph as u16, color));
		}
	}
	cells
}

#[cfg(test)]
mod tests {
	use super::*;

	fn rows(look: &Look) -> std::collections::BTreeSet<i32> {
		cells(look).iter().map(|cell| cell.1).collect()
	}

	#[test]
	fn lids_close_by_rows_down_to_one_line() {
		let mut last = usize::MAX;
		for step in (0..=10).rev() {
			let count = rows(&Look { lid: step as f32 / 10.0, ..Look::REST }).len();
			assert!(count <= last, "rows grew while closing: {count} after {last}");
			last = count;
		}
		// The lid line and the lashes.
		assert!(last <= 3);
		assert!(rows(&Look::REST).len() >= 11);
	}

	#[test]
	fn the_pupil_follows_the_look_and_stays_inside() {
		let pupil = |look: &Look| {
			let dots: Vec<_> = cells(look).into_iter().filter(|cell| cell.2 == b'.' as u16 && cell.3 == WHITE).collect();
			assert!(!dots.is_empty(), "no highlight for {look:?}");
			dots.iter().map(|cell| cell.0).sum::<i32>() as f32 / dots.len() as f32
		};
		let left = pupil(&Look { x: -1.0, ..Look::REST });
		let right = pupil(&Look { x: 1.0, ..Look::REST });
		assert!(left < pupil(&Look::REST) && pupil(&Look::REST) < right);
		for look in [Look { x: -1.0, y: -1.0, ..Look::REST }, Look { x: 1.0, y: 1.0, pupil: 0.13, ..Look::REST }] {
			assert!(cells(&look).iter().all(|cell| (0..COLUMNS).contains(&cell.0) && (0..ROWS).contains(&cell.1)));
		}
	}

	#[test]
	fn the_outline_does_not_move_with_the_look_or_the_shimmer() {
		let outline = |look: &Look| -> Vec<(i32, i32)> {
			cells(look).into_iter().filter(|cell| cell.3 == LILAC).map(|cell| (cell.0, cell.1)).collect()
		};
		let rest = outline(&Look::REST);
		assert_eq!(rest, outline(&Look { x: 0.7, y: -1.0, breath: 3, ..Look::REST }));
		// A tiny move of the look draws the same picture: no trembling.
		assert_eq!(cells(&Look::REST), cells(&Look { x: 0.04, y: 0.2, lid: 0.99, ..Look::REST }));
	}

	#[test]
	fn the_squint_keeps_a_closed_even_outline() {
		for step in 0..=10 {
			let look = Look { smile: step as f32 / 10.0, ..Look::REST };
			let outline: Vec<(i32, i32)> = cells(&look).into_iter().filter(|cell| cell.3 == LILAC).map(|cell| (cell.0, cell.1)).collect();
			let columns: std::collections::BTreeSet<i32> = outline.iter().map(|cell| cell.0).collect();
			let (first, last) = (*columns.first().unwrap(), *columns.last().unwrap());
			assert_eq!(columns.len() as i32, last - first + 1, "a gap in the outline at smile {step}");
			assert!(outline.iter().all(|&(column, row)| outline.contains(&(COLUMNS - 1 - column, row))), "lopsided at smile {step}");
			// The lower lid is an arch: it is higher in the middle than at the corners.
			let lowest = |column: i32| outline.iter().filter(|cell| cell.0 == column).map(|cell| cell.1).max().unwrap();
			if step >= 6 {
				assert!(lowest(COLUMNS / 2) < lowest(first + 2), "no arch at smile {step}");
			}
			// The iris still shows.
			assert!(cells(&look).iter().any(|cell| cell.3 == BRIGHT), "no iris at smile {step}");
		}
	}

	#[test]
	fn the_shimmer_changes_only_a_few_cells() {
		let (a, b) = (cells(&Look::REST), cells(&Look { breath: 1, ..Look::REST }));
		assert_eq!(a.len(), b.len());
		let glyphs = a.iter().zip(&b).filter(|(a, b)| a.2 != b.2).count();
		assert!(glyphs > 0 && glyphs < a.len() / 8, "{glyphs} of {}", a.len());
	}
}
