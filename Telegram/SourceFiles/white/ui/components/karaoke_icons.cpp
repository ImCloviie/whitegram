// This is the source code of Whitegram for Desktop.
//
// Copyright @Whitegram, 2026
#include "white/ui/components/karaoke_icons.h"

#include "ui/style/style_core_scale.h"

#include <QtCore/QHash>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtSvg/QSvgRenderer>

#include <array>
#include <cmath>

namespace WhiteUi {
namespace {

// Bodies of 24x24 pictures: white on nothing, coloured when rendered; the order is the one of KaraokeIcon.
[[nodiscard]] const char *Body(KaraokeIcon icon) {
	static const auto bodies = std::array<const char*, int(KaraokeIcon::Count)>{
		R"svg(<path d="M12 20.5C5.5 16 2.8 12.6 2.8 8.9 2.8 6 5 4 7.5 4 9.4 4 11.1 5 12 6.7 12.9 5 14.6 4 16.5 4 19 4 21.2 6 21.2 8.9 21.2 12.6 18.5 16 12 20.5Z" fill="#fff" stroke="none"/>)svg", // Heart
		R"svg(<path d="M20.5 14.2A8.8 8.8 0 1 1 9.8 3.5 7 7 0 0 0 20.5 14.2Z" fill="#fff" stroke="none"/>)svg", // Moon
		R"svg(<path d="M3 6v13M3 16h18M21 19v-4a3.5 3.5 0 0 0-3.500-3.500H11V16"/><circle cx="7" cy="11.500" r="2" fill="#fff" stroke="none"/>)svg", // Bed
		R"svg(<path d="M7 19.5A4.7 4.7 0 0 1 6.3 10.15 6.3 6.3 0 0 1 18.3 10 4.8 4.8 0 0 1 17.4 19.5Z" fill="#fff" stroke="none"/>)svg", // Cloud
		R"svg(<path d="M7 14.5A4.2 4.2 0 0 1 6.4 6.15 5.8 5.8 0 0 1 17.5 6.3 4.2 4.2 0 0 1 17 14.5Z" fill="#fff" stroke="none"/><path d="M8 18l-1 2.6M12.5 18l-1 2.6M17 18l-1 2.6"/>)svg", // Rain
		R"svg(<path d="M12 2.5v19M9.3 4.3l2.7 2.6 2.7-2.6M9.3 19.7l2.7-2.6 2.7 2.6" stroke-width="1.8" transform="rotate(0 12 12)"/><path d="M12 2.5v19M9.3 4.3l2.7 2.6 2.7-2.6M9.3 19.7l2.7-2.6 2.7 2.6" stroke-width="1.8" transform="rotate(60 12 12)"/><path d="M12 2.5v19M9.3 4.3l2.7 2.6 2.7-2.6M9.3 19.7l2.7-2.6 2.7 2.6" stroke-width="1.8" transform="rotate(120 12 12)"/>)svg", // Snow
		R"svg(<circle cx="12" cy="12" r="4.6" fill="#fff" stroke="none"/><path d="M12 2.5v2M12 19.5v2M2.5 12h2M19.5 12h2M5.3 5.3l1.4 1.4M17.3 17.3l1.4 1.4M5.3 18.7l1.4-1.4M17.3 6.7l1.4-1.4"/>)svg", // Sun
		R"svg(<path d="M2.5 18.5h19M12 5v3.5M4.3 10.5l2.2 1.8M19.7 10.5l-2.2 1.8"/><path d="M7 18.5a5 5 0 0 1 10 0Z" fill="#fff" stroke="none"/>)svg", // Sunrise
		R"svg(<circle cx="12" cy="12" r="9"/><path d="M12 7v5.2l3.3 2"/>)svg", // Clock
		R"svg(<circle cx="12" cy="13" r="7.5"/><path d="M12 9.2v4l2.5 1.5M3 6.5l3.5-3M21 6.5l-3.5-3"/>)svg", // Alarm
		R"svg(<circle cx="12" cy="13.8" r="7.4"/><path d="M12 13.8l2.8-3M9.5 2.8h5M12 2.8v3.2"/>)svg", // Stopwatch
		R"svg(<path d="M6 3h12M6 21h12M7.5 3v3.5L12 12l4.5-5.5V3M7.5 21v-3.5L12 12l4.5 5.5V21"/>)svg", // Hourglass
		R"svg(<rect x="3.5" y="5" width="17" height="15.5" rx="3"/><path d="M3.5 10h17M8 2.8v4M16 2.8v4"/>)svg", // Calendar
		R"svg(<path d="M12 3.5C17.2 3.5 21.5 6.9 21.5 11.3S17.2 19.1 12 19.1C11 19.1 10 19 9.1 18.7L4.5 20.8 5.4 16.9C3.6 15.5 2.5 13.5 2.5 11.3 2.5 6.9 6.8 3.5 12 3.5Z" fill="#fff" stroke="none"/>)svg", // Message
		R"svg(<circle cx="9" cy="8" r="3.7" fill="#fff" stroke="none"/><path d="M2 19.5C2 15.7 5.1 13.5 9 13.5S16 15.7 16 19.5Z" fill="#fff" stroke="none"/><circle cx="17.2" cy="9" r="2.8" fill="#fff" stroke="none"/><path d="M17.3 13.5C20.1 13.7 22.2 15.5 22.2 18.5H18C17.9 16.6 17.2 15 15.8 13.8 16.3 13.6 16.8 13.5 17.3 13.5Z" fill="#fff" stroke="none"/>)svg", // People
		R"svg(<rect x="2.5" y="7" width="16.5" height="10" rx="3"/><path d="M21.8 10.5v3"/><rect x="5" y="9.5" width="7" height="5" rx="1.2" fill="#fff" stroke="none"/>)svg", // Battery
		R"svg(<path d="M3 7.5L7.7 11.5 12 4.5 16.3 11.5 21 7.5 19.3 17.5H4.7Z" fill="#fff" stroke="none"/><path d="M5.5 20.8h13"/>)svg", // Crown
		R"svg(<path d="M3.5 8V6A2.5 2.5 0 0 1 6 3.5H8M16 3.5H18A2.5 2.5 0 0 1 20.5 6V8M20.5 16V18A2.5 2.5 0 0 1 18 20.5H16M8 20.5H6A2.5 2.5 0 0 1 3.5 18V16M9 9v1.5M15 9v1.5M8.8 14.8C10.7 16.5 13.3 16.5 15.2 14.8"/>)svg", // Face
		R"svg(<rect x="8.5" y="2.5" width="7" height="11.5" rx="3.5" fill="#fff" stroke="none"/><path d="M5 11.5A7 7 0 0 0 19 11.5M12 18.5v3"/>)svg", // Mic
		R"svg(<path d="M4 10v4M8 6.5v11M12 3.5v17M16 7.5v9M20 10v4"/>)svg", // Equalizer
		R"svg(<path d="M9 3.5H15L18.5 20.5H5.5ZM12 15.5L17.5 7"/>)svg", // Metronome
		R"svg(<circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="4.3"/>)svg", // Rings
		R"svg(<path d="M5 5l6.5 7L5 19M12.5 5l6.5 7-6.5 7" stroke-width="2.6"/>)svg", // Steps
		R"svg(<circle cx="12" cy="12" r="7"/><path d="M12 2v5M12 17v5M2 12h5M17 12h5"/><circle cx="12" cy="12" r="1.6" fill="#fff" stroke="none"/>)svg", // Target
		R"svg(<circle cx="12" cy="12" r="9"/><path d="M5.8 5.8l12.4 12.4"/>)svg", // Block
		R"svg(<path d="M9.7 3.5l-2 17M16.3 3.5l-2 17M4 9h16.5M3.5 15h16.5"/>)svg", // Hash
		R"svg(<path d="M21 3L3 10.5 10.5 13.5 13.5 21Z" fill="#fff" stroke="none"/>)svg", // Route
		R"svg(<path d="M7.5 8C2.5 8 2.5 16 7.5 16 11.5 16 12.5 8 16.5 8 21.5 8 21.5 16 16.5 16 12.5 16 11.5 8 7.5 8Z" stroke-width="2.4"/>)svg", // Infinity
		R"svg(<path d="M12 2A7.5 7.5 0 0 0 4.5 9.5C4.5 15 12 22 12 22S19.5 15 19.5 9.5A7.5 7.5 0 0 0 12 2ZM12 12.3A2.8 2.8 0 1 1 12 6.7 2.8 2.8 0 0 1 12 12.3Z" fill="#fff" stroke="none" fill-rule="evenodd"/>)svg", // Pin
		R"svg(<circle cx="12" cy="12" r="9"/><path d="M16.5 7.5L13.7 13.7 7.5 16.5 10.3 10.3Z" fill="#fff" stroke="none"/>)svg", // Compass
		R"svg(<circle cx="10.5" cy="10.5" r="6.5"/><path d="M15.5 15.5L21 21" stroke-width="2.6"/>)svg", // Search
		R"svg(<path d="M6.6 2.8L9.5 3.5 10.7 7.8 8.7 9.6C9.8 12 11.9 14.1 14.4 15.3L16.2 13.3 20.5 14.5 21.2 17.4C20.7 19.8 18.8 21.3 16.5 21.1 9.3 20.4 3.6 14.7 2.9 7.5 2.7 5.2 4.2 3.3 6.6 2.8Z" fill="#fff" stroke="none"/>)svg", // Phone
		R"svg(<circle cx="5" cy="5" r="2" fill="#fff" stroke="none"/><circle cx="5" cy="12" r="2" fill="#fff" stroke="none"/><circle cx="5" cy="19" r="2" fill="#fff" stroke="none"/><circle cx="12" cy="5" r="2" fill="#fff" stroke="none"/><circle cx="12" cy="12" r="2" fill="#fff" stroke="none"/><circle cx="12" cy="19" r="2" fill="#fff" stroke="none"/><circle cx="19" cy="5" r="2" fill="#fff" stroke="none"/><circle cx="19" cy="12" r="2" fill="#fff" stroke="none"/><circle cx="19" cy="19" r="2" fill="#fff" stroke="none"/>)svg", // Dots
		R"svg(<rect x="2.5" y="5" width="19" height="14" rx="3"/><path d="M2.5 10h19M6 15h4"/>)svg", // Card
		R"svg(<path d="M4.5 18A9 9 0 1 1 19.5 18M12 13.5l4-4.5"/>)svg", // Gauge
		R"svg(<path d="M14.5 13.7V5A2.5 2.5 0 0 0 9.5 5V13.7A4.5 4.5 0 1 0 14.5 13.7ZM12 9.5v7"/><circle cx="12" cy="17.3" r="1.9" fill="#fff" stroke="none"/>)svg", // Thermometer
		R"svg(<rect x="4.5" y="10.5" width="15" height="10.5" rx="3" fill="#fff" stroke="none"/><path d="M7.8 10.5V7.5A4.2 4.2 0 0 1 16.2 7.5V10.5"/>)svg", // Lock
		R"svg(<path d="M4 20L5 15.5 16.5 4A2.1 2.1 0 0 1 19.5 4L20 4.5A2.1 2.1 0 0 1 20 7.5L8.5 19ZM13.5 7l3.5 3.5"/>)svg", // Pencil
		R"svg(<path d="M9 6h11.5M9 12h11.5M9 18h11.5"/><circle cx="4.3" cy="6" r="1.5" fill="#fff" stroke="none"/><circle cx="4.3" cy="12" r="1.5" fill="#fff" stroke="none"/><circle cx="4.3" cy="18" r="1.5" fill="#fff" stroke="none"/>)svg", // List
		R"svg(<path d="M12.5 2C13.1 5.8 19 8.3 19 14A7 7 0 0 1 5 14C5 11.4 6.3 9.4 7.8 8 8 9.6 8.6 10.6 9.7 11.2 9.4 7.8 10.3 4.3 12.5 2Z" fill="#fff" stroke="none"/>)svg", // Flame
		R"svg(<path d="M12 2.5L14.9 8.6 21.5 9.5 16.7 14.1 17.9 20.7 12 17.5 6.1 20.7 7.3 14.1 2.5 9.5 9.1 8.6Z" fill="#fff" stroke="none"/>)svg", // Star
		R"svg(<path d="M2.5 7C4.5 4.2 7 4.2 8.8 7S13.2 9.8 15.2 7 19.5 4.2 21.5 7"/><path d="M2.5 12.5C4.5 9.7 7 9.7 8.8 12.5S13.2 15.3 15.2 12.5 19.5 9.7 21.5 12.5"/><path d="M2.5 18C4.5 15.2 7 15.2 8.8 18S13.2 20.8 15.2 18 19.5 15.2 21.5 18"/>)svg", // Wave
		R"svg(<path d="M12 2.5A7.5 7.5 0 0 0 4.5 10V21L7 19 9.5 21 12 19 14.5 21 17 19 19.5 21V10A7.5 7.5 0 0 0 12 2.5ZM9.3 11.5A1.4 1.4 0 1 1 9.3 8.7 1.4 1.4 0 0 1 9.3 11.5ZM14.7 11.5A1.4 1.4 0 1 1 14.7 8.7 1.4 1.4 0 0 1 14.7 11.5Z" fill="#fff" stroke="none" fill-rule="evenodd"/>)svg", // Ghost
		R"svg(<path d="M12 2.5C15.5 6.7 18.5 10 18.5 14A6.5 6.5 0 0 1 5.5 14C5.5 10 8.5 6.7 12 2.5Z" fill="#fff" stroke="none"/>)svg", // Drop
		R"svg(<g transform="rotate(-45 12 12)"><rect x="3" y="7.8" width="18" height="8.4" rx="4.2"/><path d="M7.2 7.8H12V16.2H7.2A4.2 4.2 0 0 1 7.2 7.8Z" fill="#fff" stroke="none"/></g>)svg", // Pill
		R"svg(<circle cx="12" cy="12" r="2.6" fill="#fff" stroke="none"/><path d="M7.5 7.5A6.4 6.4 0 0 0 7.5 16.5M16.5 7.5A6.4 6.4 0 0 1 16.5 16.5M4.5 4.5A10.6 10.6 0 0 0 4.5 19.5M19.5 4.5A10.6 10.6 0 0 1 19.5 19.5"/>)svg", // Radar
		R"svg(<path d="M9 4.5L7.5 7H5A2.5 2.5 0 0 0 2.5 9.5V17.5A2.5 2.5 0 0 0 5 20H19A2.5 2.5 0 0 0 21.5 17.5V9.5A2.5 2.5 0 0 0 19 7H16.5L15 4.5ZM12 17.3A4 4 0 1 1 12 9.3 4 4 0 0 1 12 17.3Z" fill="#fff" stroke="none" fill-rule="evenodd"/>)svg", // Camera
		R"svg(<path d="M9 17.5V5.5L19 3.5V15.5"/><circle cx="6.5" cy="17.5" r="2.7" fill="#fff" stroke="none"/><circle cx="16.5" cy="15.5" r="2.7" fill="#fff" stroke="none"/>)svg", // Music
		R"svg(<path d="M5 20v-6M12 20V4.5M19 20V10" stroke-width="3.2"/>)svg", // Chart
		R"svg(<path d="M11.2 20.6C5 16 2 12.9 2 8.8A5.2 5.2 0 0 1 10.7 5L9 9.6 12.2 12.6ZM13.8 19.9C19.3 15.6 22 12.7 22 8.8A5.2 5.2 0 0 0 13.2 5L11.7 9 15 12.2Z" fill="#fff" stroke="none"/>)svg", // BrokenHeart
		R"svg(<path d="M13.6 2L4.5 13.6H11L9.8 22 19.5 9.8H12.7Z" fill="#fff" stroke="none"/>)svg", // Bolt
		R"svg(<path d="M2 12C4.6 7.4 8 5.2 12 5.2S19.4 7.4 22 12C19.4 16.6 16 18.8 12 18.8S4.6 16.6 2 12Z"/><circle cx="12" cy="12" r="3.3" fill="#fff" stroke="none"/>)svg", // Eye
		R"svg(<circle cx="12" cy="12" r="9.2"/><path d="M7.8 12.4L10.8 15.3 16.3 9.2" stroke-width="2.4"/>)svg", // Check
		R"svg(<path d="M12 13.8C7.9 13.8 6 10.8 6 4L9.4 6.8 12 2.5 14.6 6.8 18 4C18 10.8 16.1 13.8 12 13.8Z" fill="#fff" stroke="none"/><path d="M12 13.5V21.5M12 20C8.8 20 6.8 18.5 6.2 16"/>)svg", // Flower
		R"svg(<path d="M4.8 11L6.5 6.2A2.6 2.6 0 0 1 9 4.5H15A2.6 2.6 0 0 1 17.5 6.2L19.2 11A2.6 2.6 0 0 1 21.2 13.5V18.6A1 1 0 0 1 20.2 19.6H18.2A1 1 0 0 1 17.2 18.6V17.4H6.8V18.6A1 1 0 0 1 5.8 19.6H3.8A1 1 0 0 1 2.8 18.6V13.5A2.6 2.6 0 0 1 4.8 11ZM7.3 10.6H16.7L15.5 7.2A0.8 0.8 0 0 0 14.7 6.7H9.3A0.8 0.8 0 0 0 8.5 7.2ZM6.7 15.4A1.3 1.3 0 1 0 6.7 12.8 1.3 1.3 0 0 0 6.7 15.4ZM17.3 15.4A1.3 1.3 0 1 0 17.3 12.8 1.3 1.3 0 0 0 17.3 15.4Z" fill="#fff" stroke="none" fill-rule="evenodd"/>)svg", // Car
		R"svg(<circle cx="7.3" cy="12" r="4.6" stroke-width="2.4"/><path d="M12 12H21.5V16M17.3 12V15" stroke-width="2.4"/>)svg", // Key
		R"svg(<path d="M7 2.8H17L16.6 8A4.6 4.6 0 0 1 7.4 8ZM12 12.6V21M8.3 21H15.7"/><path d="M7.4 7H16.6L16.4 8.4A4.5 4.5 0 0 1 7.6 8.4Z" fill="#fff" stroke="none"/>)svg", // Glass
		R"svg(<path d="M12 8.2C10.4 4 6.6 2.8 4 4 1.6 5.4 2.4 11.2 5.6 12.6 3.6 14.2 4.4 18.8 7.4 19.6 10 20.2 11.6 16.8 12 13.8 12.4 16.8 14 20.2 16.6 19.6 19.6 18.8 20.4 14.2 18.4 12.6 21.6 11.2 22.4 5.4 20 4 17.4 2.8 13.6 4 12 8.2Z" fill="#fff" stroke="none"/>)svg", // Butterfly
		R"svg(<path d="M3.5 9H17V15A5 5 0 0 1 12 20H8.5A5 5 0 0 1 3.5 15Z" fill="#fff" stroke="none"/><path d="M17 10.5H18.4A2.5 2.5 0 0 1 18.4 15.5H16.5M7.6 2.8V5.6M12.6 2.8V5.6"/>)svg", // Coffee
		R"svg(<rect x="2.5" y="5" width="19" height="14" rx="3"/><path d="M4 7.5L12 13.4 20 7.5"/>)svg", // Envelope
		R"svg(<path d="M3.5 8.2H20.5V12.2H3.5ZM5.2 12.2V20.8H18.8V12.2M12 8.2V20.8M12 8.2C8.6 8.2 6.6 7 7 4.8 7.6 2.6 11 3 12 8.2 13 3 16.4 2.6 17 4.8 17.4 7 15.4 8.2 12 8.2Z"/>)svg", // Gift
		R"svg(<path d="M9.2 17.4C9.2 14.8 5.6 13.4 5.6 8.9A6.4 6.4 0 0 1 18.4 8.9C18.4 13.4 14.8 14.8 14.8 17.4ZM9.8 21.2H14.2"/>)svg", // Bulb
		R"svg(<rect x="3.5" y="3.5" width="17" height="17" rx="4.5"/><circle cx="8.4" cy="8.4" r="1.6" fill="#fff" stroke="none"/><circle cx="12" cy="12" r="1.6" fill="#fff" stroke="none"/><circle cx="15.6" cy="15.6" r="1.6" fill="#fff" stroke="none"/>)svg", // Dice
		R"svg(<path d="M12 1.8C16 4.8 17.2 9 16.6 14.6H7.4C6.8 9 8 4.8 12 1.8ZM12 10.4A1.9 1.9 0 1 0 12 6.6 1.9 1.9 0 0 0 12 10.4Z" fill="#fff" stroke="none" fill-rule="evenodd"/><path d="M6.6 11.2L3.8 14.6V18.4L7.4 16.4ZM17.4 11.2L20.2 14.6V18.4L16.6 16.4Z" fill="#fff" stroke="none"/><path d="M12 17.6V21.5"/>)svg", // Rocket
		R"svg(<path d="M12 1.8C16.2 1.8 18.8 5 18.8 8.8 18.8 12.8 15.6 16.6 12 16.6S5.2 12.8 5.2 8.8C5.2 5 7.8 1.8 12 1.8ZM12 16L14 18.6H10Z" fill="#fff" stroke="none"/><path d="M12 18.5C12 20.3 13.5 20.4 13 22.4" stroke-width="1.6"/>)svg", // Balloon
		R"svg(<path d="M12 2.4A8.6 8.6 0 0 0 3.4 11C3.4 13.8 4.8 15.8 7 17.1V19.9A1.6 1.6 0 0 0 8.6 21.5H15.4A1.6 1.6 0 0 0 17 19.9V17.1C19.2 15.8 20.6 13.8 20.6 11A8.6 8.6 0 0 0 12 2.4ZM8.6 13.9A2.3 2.3 0 1 1 8.6 9.3 2.3 2.3 0 0 1 8.6 13.9ZM15.4 13.9A2.3 2.3 0 1 1 15.4 9.3 2.3 2.3 0 0 1 15.4 13.9ZM12 14.4L13.2 16.8H10.8Z" fill="#fff" stroke="none" fill-rule="evenodd"/>)svg", // Skull
		R"svg(<g transform="rotate(-45 12 12)"><rect x="0.8" y="8.4" width="11.8" height="7.2" rx="3.6"/><rect x="11.4" y="8.4" width="11.8" height="7.2" rx="3.6"/><path d="M8.8 12H15.2"/></g>)svg", // Chain
		R"svg(<path d="M2 14.8H14V19H2Z" fill="#fff" stroke="none"/><path d="M17.6 15V18.8M21.4 15V18.8M17.6 11.4C17.6 8.6 21.4 9 21.4 5.8 21.4 4.6 20.8 3.6 20 3"/>)svg", // Cigarette
		R"svg(<path d="M6.6 4H17.4L22 9.6 12 21 2 9.6ZM2.4 9.6H21.6M12 20.4L8 9.6 10.2 4.4M12 20.4L16 9.6 13.8 4.4" stroke-width="1.7"/>)svg", // Diamond
		R"svg(<rect x="1.8" y="5.5" width="20.4" height="13" rx="2.8"/><circle cx="12" cy="12" r="2.8" fill="#fff" stroke="none"/><path d="M5.8 12H5.9M18.1 12H18.2" stroke-width="2.4"/>)svg", // Banknote
	};
	return bodies[int(icon)];
}

[[nodiscard]] QImage Render(KaraokeIcon icon, int size, QRgb color) {
	auto result = QImage(size, size, QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	p.setRenderHint(QPainter::Antialiasing);
	auto drawing = QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><g fill=\"none\" stroke=\"#fff\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\">");
	drawing += Body(icon);
	drawing += "</g></svg>";
	QSvgRenderer(drawing).render(&p, QRectF(result.rect()));
	p.setCompositionMode(QPainter::CompositionMode_SourceIn);
	p.fillRect(result.rect(), QColor::fromRgb(color));
	return result;
}

} // namespace

void PaintKaraokeIcon(QPainter &p, KaraokeIcon icon, const QRectF &rect, QColor color) {
	const auto size = int(std::ceil(rect.width() * style::DevicePixelRatio()));
	if (size <= 0 || !color.alpha()) {
		return;
	}
	static auto cache = QHash<quint64, QImage>();
	const auto key = (quint64(int(icon)) << 48) | (quint64(size & 0xFFFF) << 32) | quint64(color.rgb());
	auto i = cache.constFind(key);
	if (i == cache.cend()) {
		// shortcut: the whole cache goes at once, keep the used ones if resizing a card ever stutters.
		if (cache.size() > 256) {
			cache.clear();
		}
		i = cache.insert(key, Render(icon, size, color.rgb()));
	}
	const auto opacity = p.opacity();
	const auto smooth = p.renderHints().testFlag(QPainter::SmoothPixmapTransform);
	p.setOpacity(opacity * color.alphaF());
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(rect, *i);
	p.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
	p.setOpacity(opacity);
}

} // namespace WhiteUi
