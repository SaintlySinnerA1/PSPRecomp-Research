# How these FFmpeg libraries were built

FFmpeg 7.1, unmodified, LGPL 2.1 or later (`COPYING.LGPLv2.1`). Shared
libraries with only the parts the games need.

- Source: <https://ffmpeg.org/releases/ffmpeg-7.1.tar.xz>,
  sha256 `40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6`
- Tools: clang (llvm-mingw, x86_64), GNU make, a POSIX shell. No nasm.

```sh
sh ../src/configure --prefix=../install --target-os=mingw64 --arch=x86_64 \
  --cc=clang --cxx=clang++ --ar=llvm-ar --nm=llvm-nm --ranlib=llvm-ranlib \
  --strip=llvm-strip --windres=x86_64-w64-mingw32-windres \
  --enable-shared --disable-static --disable-programs --disable-doc \
  --disable-network --disable-autodetect --disable-avdevice --enable-swscale \
  --disable-postproc --disable-avfilter --disable-everything --disable-x86asm \
  --enable-decoder=atrac3 --enable-decoder=atrac3p --enable-decoder=h264 \
  --enable-parser=h264 --enable-demuxer=wav --enable-demuxer=mpegps \
  --enable-demuxer=h264 --enable-bsf=extract_extradata --enable-protocol=file
make -j8
llvm-strip libavcodec/avcodec-61.dll
```

On Windows two things got in the way: `configure` needs `TMPDIR` with forward
slashes, and a native `make` cannot read `/c/...` paths (write `C:/...` in
`Makefile` and `ffbuild/config.mak`).

`avcodec-61.dll` was built this way on 2026-12-28, to add `atrac3` (Monster
Hunter Freedom Unite's music). The other four libraries and the import
libraries are from the earlier build of the same release with the same switches
but without `atrac3`; none of them depends on the list of decoders.
