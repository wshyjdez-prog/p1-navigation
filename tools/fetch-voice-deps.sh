#!/usr/bin/env bash
# 1 号：准备 LinuxVoiceAdapter 的第三方依赖与离线语音资源（不进 Git，按 SHA256 校验）。
# 结果目录 third_party/voice/：
#   sherpa-onnx/                     sherpa-onnx 2.0.4 预编译库和 C 头文件（Apache-2.0；内含 onnxruntime MIT）
#   android/sherpa-onnx-2.0.4.aar    同一版本的安卓库，构建安卓应用时使用
#   resources/                       随应用分发的离线资源 → 安装到 share/p1-navigation/voice
#     x-asr-zh-en-480ms/             X-ASR 中英流式识别模型，int8（Apache-2.0）
#     sense-voice-small/             SenseVoice-Small 整句识别模型，int8（FunASR 模型许可 1.1，须注明出处）
#     piper/                         Piper 2023.11.14-2 运行时（MIT；内含 espeak-ng GPL-3.0、onnxruntime MIT）
#     piper-voice/                   zh_CN-huayan-medium 音色（许可见 rhasspy/piper-voices MODEL_CARD，未核实）
# 系统包（需 sudo，由用户执行）：sudo apt install libpulse-dev bzip2
# 只含最终方案的依赖：播报 Piper（DEC-20261123-1-voice-backend-01），识别 sherpa-onnx（DEC-20261231-1-voice-asr-01）。
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TP="$ROOT/third_party/voice"
DL="$TP/downloads"
mkdir -p "$DL" "$TP/resources"

fetch() {  # 目录 文件名 URL SHA256
  local dir="$DL/$1" file="$2" url="$3" sum="$4"
  mkdir -p "$dir"
  if [[ ! -f "$dir/$file" ]] || ! echo "$sum  $dir/$file" | sha256sum -c --quiet - 2>/dev/null; then
    echo "下载 $file"
    # WSL 的部分 IPv6 路由会停在 0 字节后报 curl(56)；固定 IPv4 并允许
    # 网络错误重试，避免每次都从用户目录重新判断问题。
    curl --ipv4 -fL --retry 5 --retry-all-errors --retry-delay 2 \
      --connect-timeout 30 -o "$dir/$file.part" "$url"
    mv "$dir/$file.part" "$dir/$file"
  fi
  echo "$sum  $dir/$file" | sha256sum -c --quiet - || { echo "校验失败: $file" >&2; exit 1; }
}

SHERPA=https://github.com/k2-fsa/sherpa-onnx/releases/download
fetch sherpa-onnx sherpa-onnx-v2.0.4-linux-x64-shared-no-tts-lib.tar.bz2 \
  $SHERPA/v2.0.4/sherpa-onnx-v2.0.4-linux-x64-shared-no-tts-lib.tar.bz2 \
  dcf27991f0c4becbc631087df6bb7459ebd9a87cbf7d92d5fbd4c77a7ba61293
fetch sherpa-onnx c-api.h \
  https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/v2.0.4/sherpa-onnx/c-api/c-api.h \
  584fab7e0a2e5efc2655fcf181f5949bf2fb506fbec0994c042cdf57b3ed277b
fetch sherpa-onnx sherpa-onnx-2.0.4.aar \
  $SHERPA/v2.0.4/sherpa-onnx-2.0.4.aar \
  1a0408dd0b315e20c2f7a340476c56e5581e923f44e0dc38e9f7750640905efc
fetch asr-models x-asr-480ms-int8.tar.bz2 \
  $SHERPA/asr-models/sherpa-onnx-x-asr-480ms-streaming-zipformer-transducer-zh-en-int8-2026-06-05.tar.bz2 \
  14919f03b74d9001fc8f2689c2ab1ea42c436db269e8c809144492f41612bfff
fetch asr-models sense-voice-int8.tar.bz2 \
  $SHERPA/asr-models/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17.tar.bz2 \
  7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e
fetch piper piper_linux_x86_64.tar.gz \
  https://github.com/rhasspy/piper/releases/download/2023.11.14-2/piper_linux_x86_64.tar.gz \
  a50cb45f355b7af1f6d758c1b360717877ba0a398cc8cbe6d2a7a3a26e225992
fetch piper-voice zh_CN-huayan-medium.onnx \
  https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/zh/zh_CN/huayan/medium/zh_CN-huayan-medium.onnx \
  9929917bf8cabb26fd528ea44d3a6699c11e87317a14765312420be230be0f3d
fetch piper-voice zh_CN-huayan-medium.onnx.json \
  https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/zh/zh_CN/huayan/medium/zh_CN-huayan-medium.onnx.json \
  d521dc45504a8ccc99e325822b35946dd701840bfb07e3dbb31a40929ed6a82b

# 解压到各自目录（下载内容视为不可信数据，只解压不执行其中脚本）
if [[ ! -f "$TP/sherpa-onnx/lib/libsherpa-onnx-c-api.so" ]]; then
  mkdir -p "$TP/sherpa-onnx"
  tar -xjf "$DL/sherpa-onnx/sherpa-onnx-v2.0.4-linux-x64-shared-no-tts-lib.tar.bz2" -C "$TP/sherpa-onnx" --strip-components=1 --no-same-owner
fi
install -D -m 0644 "$DL/sherpa-onnx/c-api.h" "$TP/sherpa-onnx/include/sherpa-onnx/c-api/c-api.h"
install -D -m 0644 "$DL/sherpa-onnx/sherpa-onnx-2.0.4.aar" "$TP/android/sherpa-onnx-2.0.4.aar"
unpack_model() {  # 压缩包 目标目录 文件...：只取识别用得到的文件
  local pack="$DL/asr-models/$1" to="$TP/resources/$2"; shift 2
  local file missing=
  for file in "$@"; do [[ -f "$to/$file" ]] || missing=1; done
  [[ -n "$missing" ]] || return 0
  mkdir -p "$to"
  tar -xjf "$pack" -C "$to" --strip-components=1 --no-same-owner --wildcards "${@/#/*/}"
}
unpack_model x-asr-480ms-int8.tar.bz2 x-asr-zh-en-480ms encoder.int8.onnx decoder.onnx joiner.int8.onnx tokens.txt
unpack_model sense-voice-int8.tar.bz2 sense-voice-small model.int8.onnx tokens.txt
if [[ ! -x "$TP/resources/piper/piper" ]]; then
  tar -xzf "$DL/piper/piper_linux_x86_64.tar.gz" -C "$TP/resources"
fi
mkdir -p "$TP/resources/piper-voice"
cp -u "$DL/piper-voice/"* "$TP/resources/piper-voice/"

echo "语音依赖就绪：$TP"
du -sh "$TP/resources"/* 2>/dev/null
