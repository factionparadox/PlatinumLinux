# Copyright 2026 Platinum Linux
# Distributed under the terms of the GNU General Public License v2

EAPI=8

inherit font

DESCRIPTION="Public domain typeface inspired by Chicago, by Robin Casady"
HOMEPAGE="https://fontlibrary.org/en/font/chicagoflf"
SRC_URI="https://fontlibrary.org/assets/downloads/chicagoflf/a2e4a3d14e40fa7076a0a1bc06f3de43/chicagoflf.zip -> ${P}.zip"
S="${WORKDIR}/chicago"

LICENSE="public-domain"
SLOT="0"
KEYWORDS="~amd64"

BDEPEND="app-arch/unzip"

FONT_SUFFIX="ttf"
