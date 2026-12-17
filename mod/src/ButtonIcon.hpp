// The on-screen button's look: a vanilla-style grey slot with an open book on it, as two SVGs (normal, pressed).
//
// Same recipe as BedrockTools' zoom button (github.com/QYCottage/BedrockTools, MIT): the launcher draws the SVG
// itself, so the button needs no background colour and no text; the pressed picture shrinks the inner panel to 85 %
// inside the fixed outer frame, which reads as a pushed-in key. The palette is the vanilla inventory one
// (C6C6C6 / 8B8B8B / 5B5B5B / 373737). The glyph is ours.
#pragma once
#include <string>

namespace nb::icon {

namespace detail {
inline const char* head() {
    return "<svg viewBox=\"0 0 64 64\" xmlns=\"http://www.w3.org/2000/svg\">"
           "<rect x=\"2\" y=\"2\" width=\"60\" height=\"60\" fill=\"#C6C6C6\" stroke=\"#373737\" stroke-width=\"2\"/>";
}
inline const char* panel() {
    return "<rect x=\"6\" y=\"6\" width=\"52\" height=\"52\" fill=\"#8B8B8B\" stroke=\"#5B5B5B\" stroke-width=\"2\"/>";
}
// An open book: dark cover, two light pages, a spine line and three text lines per page.
inline const char* glyph() {
    return "<path fill=\"#373737\" d=\"M10,20 L32,25 L54,20 L54,48 L32,53 L10,48 Z\"/>"
           "<path fill=\"#E8E8E8\" d=\"M13,23 L30,27.5 L30,49 L13,44.5 Z\"/>"
           "<path fill=\"#E8E8E8\" d=\"M34,27.5 L51,23 L51,44.5 L34,49 Z\"/>"
           "<path fill=\"none\" stroke=\"#373737\" stroke-width=\"2\" d=\"M32,25.5 L32,52\"/>"
           "<path fill=\"none\" stroke=\"#8B8B8B\" stroke-width=\"1.5\" d=\""
           "M16,31.5 L27,34 M16,36.5 L27,39 M16,41.5 L27,44 "
           "M37,34 L48,31.5 M37,39 L48,36.5 M37,44 L48,41.5\"/>";
}
}  // namespace detail

// Resting picture.
inline std::string normal() {
    return std::string(detail::head()) + detail::panel() + detail::glyph() + "</svg>";
}

// Pressed picture: the panel and the glyph at 85 % around the centre, the frame stays.
inline std::string pressed() {
    return std::string(detail::head()) + "<g transform=\"translate(32, 32) scale(0.85) translate(-32, -32)\">" + detail::panel() +
           detail::glyph() + "</g></svg>";
}

}  // namespace nb::icon
