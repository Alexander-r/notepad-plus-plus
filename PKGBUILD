pkgname=notepad-plus-plus-qt
pkgver=8.9.9.1.r7326.45dbd9050
pkgrel=1
pkgdesc="Notepad and source code editor (Qt port of Notepad++)"
license=('GPL-3.0-or-later')
url="https://github.com/Alexander-r/notepad-plus-plus.git"
arch=('x86_64')
depends=('qt6-base' 'qt6-5compat' 'hunspell' 'hicolor-icon-theme' 'qtermwidget' 'libxml2' 'libxslt')
makedepends=('cmake' 'git')
source=('git+https://github.com/Alexander-r/notepad-plus-plus.git')
sha256sums=('SKIP')

pkgver() {
  cd "$srcdir/notepad-plus-plus"
  local version
  version=$(sed -nE 's/^project\(NotepadPlusPlus VERSION ([^ )]+).*/\1/p' CMakeLists.txt)
  printf "%s.r%s.%s" "$version" "$(git rev-list --count HEAD)" "$(git rev-parse --short HEAD)"
}

build() {
  cd "$srcdir/notepad-plus-plus"
  cmake -B build \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_BUILD_TYPE=None \
    -DNPP_BUILD_TESTS=OFF
  cmake --build build
}

package() {
  cd "$srcdir/notepad-plus-plus"
  DESTDIR="$pkgdir" cmake --install build
  install -Dm644 LICENSE -t "$pkgdir/usr/share/licenses/notepad-plus-plus/"
}
