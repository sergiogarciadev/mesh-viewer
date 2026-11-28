# Maintainer: Sergio
pkgname=mesh-viewer
pkgver=0.1.0
pkgrel=1
pkgdesc="3D mesh, CAD, point cloud, and Gaussian splat viewer in raylib"
arch=('x86_64')
license=('MIT')
depends=(
    'zlib'
    'libzip'
    'libwebp'
    'opencascade'
    'libglvnd'
    'libx11'
    'libxcursor'
    'libxinerama'
    'libxrandr'
    'libxi'
)
makedepends=(
    'cmake'
    'ninja'
    'git'
    'nlohmann-json'
    'pkgconf'
)
source=('mesh-viewer.desktop')
sha256sums=('SKIP')

build() {
    local fc_opts=()
    if [[ -d "$startdir/build/_deps" ]]; then
        fc_opts+=(-DFETCHCONTENT_BASE_DIR="$startdir/build/_deps")
    fi

    cmake -S "$startdir" -B "$srcdir/build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        "${fc_opts[@]}"
    cmake --build "$srcdir/build" -j"$(nproc)" --target mesh-viewer
}

package() {
    install -Dm755 "$srcdir/build/mesh-viewer" "$pkgdir/usr/bin/mesh-viewer"
    install -Dm644 "$srcdir/mesh-viewer.desktop" "$pkgdir/usr/share/applications/mesh-viewer.desktop"
    install -Dm644 "$startdir/README.md" "$pkgdir/usr/share/doc/$pkgname/README.md"
}
