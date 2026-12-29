#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Draws the README's buttons, so none of them depends on an outside service. Run it after changing the version
# in CMakeLists.txt; test_ui checks that they agree.
import pathlib, re
from html import escape

root = pathlib.Path(__file__).resolve().parent.parent
version = re.search(r"project\(reostation VERSION ([\d.]+)", (root / "CMakeLists.txt").read_text()).group(1)
narrow, wide = "iljtfI.,:;'|! ", "mwMW@%"


def width(text):
    return round(sum(3.6 if c in narrow else 9.6 if c in wide else 7.4 if c.isupper() else 6.4 for c in text))


def badge(name, left, right, colour):
    a, b = width(left) + 14, width(right) + 14
    label = escape(f"{left}: {right}")
    text = lambda x, w, t: (f'<text x="{x + w / 2:g}" y="14" textLength="{w - 14}" lengthAdjust="spacingAndGlyphs">{escape(t)}</text>')
    (root / "docs/images/badges" / f"{name}.svg").write_text(
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{a + b}" height="20" viewBox="0 0 {a + b} 20" role="img" aria-label="{label}">\n'
        f'<title>{label}</title>\n<clipPath id="c"><rect width="{a + b}" height="20" rx="4"/></clipPath>\n'
        f'<g clip-path="url(#c)"><rect width="{a}" height="20" fill="#3d444d"/><rect x="{a}" width="{b}" height="20" fill="{colour}"/></g>\n'
        f'<g fill="#fff" text-anchor="middle" font-family="Verdana,DejaVu Sans,Geneva,sans-serif" font-size="11">\n'
        f'{text(0, a, left)}\n{text(a, b, right)}\n</g>\n</svg>\n')


badge("version", "version", version + " beta", "#b26a00")
badge("license", "license", "GPL 3.0 or later", "#1f7a37")
badge("platform", "platforms", "Linux, Windows", "#1168a7")
badge("ko-fi", "Ko-fi", "leave a tip", "#c93c37")
