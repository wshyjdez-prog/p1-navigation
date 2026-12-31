#!/usr/bin/env bash
# 生成 Ubuntu 24.04 (amd64) 的安装包，包含桌面客户端、地图服务端和 FMM 匹配程序。
# 用法：packaging/linux/build-deb.sh <Release 构建目录> <FMM 前缀> <输出目录>
#   构建目录须以 -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX=/opt/p1-navigation
#   -DP1_VOICE_RESOURCE_SOURCE=/opt/p1-navigation/share/p1-navigation/voice 配置。
#   FMM 前缀由 tools/build-fmm-backend.sh 生成；语音模型由 tools/fetch-voice-deps.sh 下载。
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
build="$(cd "$1" && pwd)"; fmm="$(cd "$2" && pwd)"; mkdir -p "$3"; out="$(cd "$3" && pwd)"
version="$(sed -nE 's/^project\(P1Navigation VERSION ([0-9.]+).*/\1/p' "$repo/CMakeLists.txt")"
root="$(mktemp -d)"; trap 'rm -rf "$root"' EXIT
chmod 0755 "$root"
app="$root/opt/p1-navigation"

DESTDIR="$root" cmake --install "$build" --strip >/dev/null
# 开发用的头文件和命令行工具不进安装包。
rm -rf "$app/include" "$app/bin/p1-storage-cli"

# 地图匹配程序：把写死的本机库路径换成相对路径。
mkdir -p "$app/libexec" "$app/lib"
install -m 0755 "$fmm/bin/fmm" "$fmm/bin/ubodt_gen" "$app/libexec/"
install -m 0755 "$fmm/lib/libFMMLIB.so" "$app/lib/"
python3 - "$app/libexec/fmm" "$app/libexec/ubodt_gen" <<'P'
import re,subprocess,sys
for path in sys.argv[1:]:
    old=re.search(r'\[(.*)\]',next(l for l in subprocess.check_output(['readelf','-d',path],text=True).splitlines() if 'RUNPATH' in l)).group(1).encode()
    new=b'$ORIGIN/../lib'
    data=open(path,'rb').read()
    assert data.count(old+b'\0')==1 and len(new)<=len(old)
    open(path,'wb').write(data.replace(old+b'\0',new+b'\0'*(len(old)-len(new))+b'\0'))
P
strip --strip-unneeded "$app/libexec/fmm" "$app/libexec/ubodt_gen" "$app/lib/libFMMLIB.so"

# 语音识别模型（X-ASR 为 Apache-2.0；SenseVoice-Small 为 FunASR 模型许可 1.1，须注明出处，见 third-party.txt）。播报音色许可不明，不打包，由用户运行安装脚本下载。
# 先清空：上面的安装会把本机已装版本的语音目录拷进来，其中可能有旧模型和用户自己下载的音色。
rm -rf "$app/share/p1-navigation/voice"
mkdir -p "$app/share/p1-navigation/voice"
cp -r "$repo/third_party/voice/resources/x-asr-zh-en-480ms" "$repo/third_party/voice/resources/sense-voice-small" "$app/share/p1-navigation/voice/"
install -m 0755 "$repo/packaging/linux/p1-navigation-install-voice" "$app/bin/"

mkdir -p "$root/usr/bin" "$root/usr/share/applications" "$root/usr/share/icons/hicolor/scalable/apps" "$root/usr/share/doc/p1-navigation"
for program in p1-navigation p1-map-server p1-map-publish p1-navigation-install-voice; do ln -s "../../opt/p1-navigation/bin/$program" "$root/usr/bin/$program"; done
mv "$app/share/applications/p1-navigation.desktop" "$root/usr/share/applications/"; rmdir "$app/share/applications"
install -m 0644 "$repo/packaging/linux/p1-navigation.svg" "$root/usr/share/icons/hicolor/scalable/apps/"
{
  cat "$repo/packaging/linux/third-party.txt"
  printf '\n\n===== FMM (Apache-2.0) =====\n'; cat "$fmm/LICENSE.TXT"
  printf '\n\n===== G4 路径规划 (MIT) =====\n'; cat "$repo/src/algorithms/external/xingdao/LICENSE"
  printf '\n\n===== earcut.hpp (ISC) =====\n'; cat "$repo/third_party/earcut/LICENSE"
  printf '\n\n===== cpp-pinyin (Apache-2.0) =====\n'; cat "$repo/third_party/cpp-pinyin/LICENSE"
  printf '\n\n===== cpp-pinyin 普通话词典 (CC BY-SA 4.0) =====\n'; cat "$repo/third_party/cpp-pinyin/data/dialects/mandarin/License.txt"
  printf '\n\n===== rapidfuzz-cpp (MIT) =====\n'; cat "$repo/third_party/rapidfuzz-cpp/LICENSE"
} > "$root/usr/share/doc/p1-navigation/copyright"

# 依赖由实际链接的库得出。
mkdir -p "$root/debian"; printf 'Source: p1-navigation\nPackage: p1-navigation\nArchitecture: amd64\n' > "$root/debian/control"
mapfile -t programs < <(find "$app" -type f \( -perm -u+x -o -name '*.so*' \) -exec sh -c 'head -c4 "$1" | grep -q ELF' _ {} \; -print)
depends="$(cd "$root" && dpkg-shlibdeps -O --ignore-missing-info -l"$app/lib" "${programs[@]}" 2>/dev/null | sed 's/^shlibs:Depends=//')"
rm -r "$root/debian"
# Qt 在运行时才加载 OpenSSL，上面查不出来；缺少它或根证书，客户端就连不上 https:// 的地图服务器。
[[ "$depends" == *libqt6widgets6* ]] || { echo "没有得出依赖：$depends" >&2; exit 1; }
mkdir "$root/DEBIAN"
cat > "$root/DEBIAN/control" <<C
Package: p1-navigation
Version: $version
Architecture: amd64
Maintainer: P1 Linux Team <noreply@users.noreply.github.com>
Installed-Size: $(du -sk "$root" | cut -f1)
Depends: $depends, qt6-qpa-plugins, libssl3t64, ca-certificates
Recommends: fonts-noto-cjk, qt6-translations-l10n, geoclue-2.0, curl
Section: utils
Priority: optional
Homepage: https://github.com/wshyjdez-prog/p1-navigation
Description: P1 Linux navigation client and map server
 离线与在线地图、路径规划、导航和中文语音指令，含 p1-map-server 地图服务端。
 语音播报需另外运行 sudo p1-navigation-install-voice 下载。
C
find "$root" -type d -exec chmod 0755 {} +
file="$out/p1-navigation_${version}_ubuntu24.04_amd64.deb"
dpkg-deb --root-owner-group -Zxz --build "$root" "$file" >/dev/null
echo "$file"
