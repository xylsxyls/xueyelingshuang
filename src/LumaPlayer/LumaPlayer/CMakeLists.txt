cmake_minimum_required(VERSION 3.15)
if(CMAKE_SCRIPT_MODE_FILE AND DEFINED QT_DEPLOY_PROJECT)
    file(WRITE "${QT_DEPLOY_PROJECT}" [==[
APP_SOURCE = $$(QT_APP_SOURCE)
# The target Qt kit supplies the compiler, mkspec, moc, uic and deployment rules.
TEMPLATE = app
TARGET = LumaPlayer
VERSION = 1.1
QT += widgets xml network multimedia
CONFIG += release c++11
CONFIG -= debug debug_and_release
DEFINES += STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF kiss_fft_scalar=double
APP = $$APP_SOURCE
WORK = $$(LUMA_BUILD)
SDK = $$(LUMA_VENDOR_SDK)
isEmpty(WORK)|isEmpty(SDK): error(Run common/LumaPlayer/setup.sh to prepare the target SDK)
INCLUDEPATH += "$$WORK/include" "$$SDK/include" "$$SDK/include/ffmpeg" "$$SDK/include/protobuf" "$$SDK/include/mbedtls"
INCLUDEPATH += "$$APP"
# Qt 5.5 generates the platform launcher, bundle and deployment metadata.
SOURCES += "$$APP_SOURCE/main.cpp"
archive = "$$WORK/kit-lib/libLumaPlayerObjects.a"
macx: LIBS += -Wl,-force_load,$$shell_quote($$archive)
else: LIBS += -Wl,--whole-archive "$$archive" -Wl,--no-whole-archive
LIBS += -L"$$SDK/lib" -lavformat -lavcodec -lswresample -lswscale -lavutil -lSoundTouchDLL -lkissfft -lopenh264 -lprotobuf-lite -lzstd -lmbedtls
# Some SDKs split Mbed TLS into three archives.
exists($$SDK/lib/libmbedx509.a): LIBS += -lmbedx509
exists($$SDK/lib/libmbedcrypto.a): LIBS += -lmbedcrypto
for(component, $$list(everest p256m SoundTouch)) {
    exists($$SDK/lib/lib$${component}.a): LIBS += -l$$component
}
LIBS += -lz -lm
macx:!ios {
    LIBS += -lproc
    ICON = $$WORK/LumaPlayer.icns
}
android {
    DEFINES += LUMAPLAYER_ORT_LINKED
    LIBS += -L"$$WORK/runtime" -lonnxruntime
    LIBS += -landroid -llog -ldl -latomic -lOpenSLES
    ANDROID_PACKAGE_SOURCE_DIR = $$WORK/android-source
    ANDROID_EXTRA_LIBS += $$files($$WORK/runtime/*.so)
}
macx {
    QMAKE_INFO_PLIST = $$WORK/Info.plist
    LIBS += -framework CoreFoundation -framework Security -framework CoreAudio -framework AudioToolbox -framework CoreGraphics
    QMAKE_TARGET_BUNDLE_PREFIX = org.lumaplayer
}
ios {
    DEFINES += LUMAPLAYER_ORT_LINKED
    LIBS += -L"$$WORK/runtime" -lonnxruntime -framework Accelerate -framework Foundation -framework AVFoundation
    INCLUDEPATH += "$$WORK/include/LumaPlayerCore"
    payload.files = $$files($$WORK/assets/*)
    payload.path = .
    QMAKE_BUNDLE_DATA += payload
}
]==])
    return()
endif()

# Compile the client with the target CMake toolchain. The Qt 5.5 deployment
# generator links this archive and main.cpp to create the platform launcher.
if(QT_KIT_OBJECTS)
    project(LumaPlayerKit LANGUAGES C CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    find_package(Qt5 5.5.1 EXACT REQUIRED COMPONENTS Widgets Xml Network Multimedia)
    file(GLOB sources CONFIGURE_DEPENDS "*.cpp" "*.h" "*.ui")
    list(REMOVE_ITEM sources "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
    set(modules Account CDump CEncodeDecode CStringManager CSystem CTaskThreadManager
        Compress CorrespondParam DialogManager EO_XmlSax2Parser FFmpegCpp IntDateTime
        KissFFTCpp LockFreeHashMap LockFreeMap LockFreeQueue LogManager LumaPlayerCore
        ManagerBase NetChannel NetInterface NetSender ProcessWork ProtoMessageManager
        QssString QtControls Semaphore SharedMemory Variant)
    foreach(module IN LISTS modules)
        set(directory "${WORK}/include/${module}")
        file(GLOB module_sources CONFIGURE_DEPENDS "${directory}/*.cpp" "${directory}/*.cc"
            "${directory}/*.c" "${directory}/*.h" "${directory}/*.ui")
        list(APPEND sources ${module_sources})
    endforeach()
    list(FILTER sources EXCLUDE REGEX "/QtControls/(WebViewEx|COriginalWebView)[.](cpp|h)$")
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        enable_language(OBJCXX)
        list(REMOVE_ITEM sources "${WORK}/include/LumaPlayerCore/KaraokeMiniaudio.cpp")
        list(APPEND sources "${WORK}/KaraokeMiniaudio.mm")
    endif()
    add_library(LumaPlayerObjects STATIC ${sources} LumaPlayer.qrc)
    set_target_properties(LumaPlayerObjects PROPERTIES AUTOMOC ON AUTORCC ON AUTOUIC ON
        ARCHIVE_OUTPUT_DIRECTORY "${WORK}/kit-lib")
    target_include_directories(LumaPlayerObjects PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
        "${WORK}/include" "${SDK}/include" "${SDK}/include/protobuf" "${SDK}/include/mbedtls" "${SDK}/include/ffmpeg")
    target_compile_definitions(LumaPlayerObjects PUBLIC STATIC_LIB PROTO_MESSAGE_USE_RELEASE_PROTOBUF kiss_fft_scalar=double)
    target_link_libraries(LumaPlayerObjects PUBLIC Qt5::Widgets Qt5::Xml Qt5::Network Qt5::Multimedia)
    if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        target_compile_definitions(LumaPlayerObjects PRIVATE LUMAPLAYER_ORT_LINKED)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(LumaPlayerObjects PUBLIC LUMAPLAYER_X11_CAPTURE)
        add_executable(LumaPlayer main.cpp)
        set_target_properties(LumaPlayer PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${WORK}/player")
        target_link_directories(LumaPlayer PRIVATE "${SDK}/lib")
        target_link_libraries(LumaPlayer PRIVATE -Wl,--whole-archive LumaPlayerObjects -Wl,--no-whole-archive)
        foreach(component avformat avcodec swresample swscale avutil SoundTouchDLL)
            set(shared "${SDK}/lib/lib${component}.so")
            if(NOT EXISTS "${shared}")
                message(FATAL_ERROR "Missing target Linux shared library: ${shared}")
            endif()
            target_link_libraries(LumaPlayer PRIVATE "${shared}")
        endforeach()
        target_link_libraries(LumaPlayer PRIVATE kissfft protobuf-lite zstd mbedtls)
        foreach(component mbedx509 mbedcrypto everest p256m)
            if(EXISTS "${SDK}/lib/lib${component}.a")
                target_link_libraries(LumaPlayer PRIVATE "${SDK}/lib/lib${component}.a")
            endif()
        endforeach()
        target_link_libraries(LumaPlayer PRIVATE z m xcb dl pthread rt atomic)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        target_include_directories(LumaPlayerObjects PRIVATE "${WORK}/include/LumaPlayerCore")
    endif()
    return()
endif()

if(CMAKE_SCRIPT_MODE_FILE AND DEFINED VENDOR_SOURCE)
    set(patch_file "${VENDOR_SOURCE}/upstream.patch")
    file(WRITE "${patch_file}" [==[
--- a/ffmpeg/libavformat/avidec.c
+++ b/ffmpeg/libavformat/avidec.c
@@ -1117,11 +1117,12 @@
         int size;
         AVProbeData pd;
         unsigned int desc_len;
+        AVIOContext *pb;

         if (ast->sub_ctx)
             return 0;

-        AVIOContext *pb = avio_alloc_context(pkt->data + 7,
+        pb = avio_alloc_context(pkt->data + 7,
                                              pkt->size - 7,
                                              0, NULL, NULL, NULL, NULL);
         if (!pb)
@@ -1823,11 +1824,12 @@
             avi->index_loaded=2;
             ret = 0;
         }else if (tag == MKTAG('L', 'I', 'S', 'T')) {
+            uint32_t tag1;
             if (size < 4) {
                 av_log(s, AV_LOG_WARNING, "Invalid size (%u) LIST in index\n", size);
                 break;
             }
-            uint32_t tag1 = avio_rl32(pb);
+            tag1 = avio_rl32(pb);

             if (tag1 == MKTAG('I', 'N', 'F', 'O'))
                 ff_read_riff_info(s, size - 4);
--- a/ffmpeg/libavformat/flvdec.c
+++ b/ffmpeg/libavformat/flvdec.c
@@ -1289,12 +1289,13 @@

         if (st->codecpar->codec_id == AV_CODEC_ID_H264 || st->codecpar->codec_id == AV_CODEC_ID_MPEG4 ||
             (st->codecpar->codec_id == AV_CODEC_ID_HEVC && type == PacketTypeCodedFrames)) {
+            int32_t cts;
             if (size < 3) {
                 ret = AVERROR_INVALIDDATA;
                 goto leave;
             }
             // sign extension
-            int32_t cts = (avio_rb24(s->pb) + 0xff800000) ^ 0xff800000;
+            cts = (avio_rb24(s->pb) + 0xff800000) ^ 0xff800000;
             pts = av_sat_add64(dts, cts);
             if (cts < 0) { // dts might be wrong
                 if (!flv->wrong_dts)
--- a/ffmpeg/libavformat/img2dec.c
+++ b/ffmpeg/libavformat/img2dec.c
@@ -414,6 +414,7 @@
     char filename_bytes[1024];
     char *filename = filename_bytes;
     int i, res;
+    int total_size = 0;
     int ret[3] = { 0 };
     int64_t size[3] = { 0 };
     AVIOContext *f[3] = { NULL };
@@ -496,7 +497,6 @@
         }
     }

-    int total_size = 0;
     for (int i = 0; i < 3; i++) {
         if ((uint64_t)size[i] > INT_MAX - total_size)
             return AVERROR_INVALIDDATA;
@@ -1217,7 +1217,8 @@
     return 0;
 }

-#define IMAGEAUTO_DEMUXER_0(imgname, codecid)
+#define IMAGEAUTO_DEMUXER_0(imgname, codecid) \
+    static av_unused int (*const imgname ## _disabled_probe)(const AVProbeData *) = imgname ## _probe;
 #define IMAGEAUTO_DEMUXER_1(imgname, codecid)\
 const AVInputFormat ff_image_ ## imgname ## _pipe_demuxer = {\
     .name           = AV_STRINGIFY(imgname) "_pipe",\
--- a/ffmpeg/libavformat/img2enc.c
+++ b/ffmpeg/libavformat/img2enc.c
@@ -42,7 +42,7 @@
     int start_img_number;
     int img_number;
     int split_planes;       /**< use independent file for each Y, U, V plane */
-    char tmp[4][1024];
+    char tmp[4][1024 + sizeof(".tmp") - 1];
     char target[4][1024];
     int update;
     int use_strftime;
@@ -116,7 +116,7 @@
     return ret;
 }

-static int write_packet_pipe(AVFormatContext *s, AVPacket *pkt)
+static av_unused int write_packet_pipe(AVFormatContext *s, AVPacket *pkt)
 {
     VideoMuxData *img = s->priv_data;
     if (img->muxer) {
--- a/ffmpeg/libavformat/movenc.c
+++ b/ffmpeg/libavformat/movenc.c
@@ -7761,7 +7761,7 @@
     return ret;
 }

-static int avif_write_trailer(AVFormatContext *s)
+static av_unused int avif_write_trailer(AVFormatContext *s)
 {
     AVIOContext *pb = s->pb;
     MOVMuxContext *mov = s->priv_data;
--- a/ffmpeg/libavformat/rawdec.c
+++ b/ffmpeg/libavformat/rawdec.c
@@ -102,7 +102,7 @@
     return 0;
 }

-static int raw_data_read_header(AVFormatContext *s)
+static av_unused int raw_data_read_header(AVFormatContext *s)
 {
     AVStream *st = avformat_new_stream(s, NULL);
     if (!st)
--- a/ffmpeg/libavformat/matroskaenc.c
+++ b/ffmpeg/libavformat/matroskaenc.c
@@ -269,7 +269,7 @@

 /** DURATION_STRING_LENGTH must be <= 112 or the containing
  * simpletag will need more than one byte for its length field. */
-#define DURATION_STRING_LENGTH 19
+#define DURATION_STRING_LENGTH 32

 /** 2 + 1 Simpletag header, 2 + 1 + 8 Name "DURATION", rest for TagString */
 #define DURATION_SIMPLETAG_SIZE (2 + 1 + (2 + 1 + 8) + (2 + 1 + DURATION_STRING_LENGTH))
@@ -3287,7 +3287,8 @@
             const mkv_track *track = &mkv->tracks[i];

             if (track->duration_offset > 0) {
-                double duration_sec = track->duration * av_q2d(st->time_base);
+                uint64_t ns = av_rescale_q(track->duration, st->time_base, (AVRational){1, 1000000000});
+                uint64_t sec = ns / 1000000000;
                 char duration_string[DURATION_STRING_LENGTH + 1] = "";
                 ebml_master simpletag;

@@ -3296,12 +3297,12 @@

                 avio_seek(tags_bc, track->duration_offset, SEEK_SET);
                 simpletag = start_ebml_master(tags_bc, MATROSKA_ID_SIMPLETAG,
-                                              2 + 1 + 8 + 23);
+                                              DURATION_SIMPLETAG_SIZE - 3);
                 put_ebml_string(tags_bc, MATROSKA_ID_TAGNAME, "DURATION");

-                snprintf(duration_string, sizeof(duration_string), "%02d:%02d:%012.9f",
-                         (int) duration_sec / 3600, ((int) duration_sec / 60) % 60,
-                         fmod(duration_sec, 60));
+                snprintf(duration_string, sizeof(duration_string), "%02" PRIu64 ":%02u:%02u.%09u",
+                         sec / 3600, (unsigned)(sec / 60 % 60), (unsigned)(sec % 60),
+                         (unsigned)(ns % 1000000000));

                 put_ebml_binary(tags_bc, MATROSKA_ID_TAGSTRING,
                                 duration_string, DURATION_STRING_LENGTH);
--- a/ffmpeg/libavformat/vorbiscomment.c
+++ b/ffmpeg/libavformat/vorbiscomment.c
@@ -91,8 +91,8 @@
         }
         for (int i = 0; i < nb_chapters; i++) {
             AVChapter *chp = chapters[i];
-            char chapter_time[13];
-            char chapter_number[4];
+            char chapter_time[48];
+            char chapter_number[16];
             int h, m, s, ms;

             s  = av_rescale(chp->start, chp->time_base.num, chp->time_base.den);
@@ -100,6 +100,8 @@
             m  = (s / 60) % 60;
             ms = av_rescale_q(chp->start, chp->time_base, av_make_q(   1, 1000)) % 1000;
             s  = s % 60;
+            if (i > 999 || h < 0 || h > 99 || ms < 0)
+                return AVERROR(EINVAL);
             snprintf(chapter_number, sizeof(chapter_number), "%03d", i);
             snprintf(chapter_time, sizeof(chapter_time), "%02d:%02d:%02d.%03d", h, m, s, ms);
             avio_wl32(pb, 10 + 1 + 12);
--- a/ffmpeg/libavcodec/h264_parser.c
+++ b/ffmpeg/libavcodec/h264_parser.c
@@ -223,10 +223,11 @@
     if (get_bits1(gb)) { // adaptive_ref_pic_marking_mode_flag
         int i;
         for (i = 0; i < H264_MAX_MMCO_COUNT; i++) {
+            MMCOOpcode opcode;
             if (get_bits_left(gb) < 1)
                 return AVERROR_INVALIDDATA;

-            MMCOOpcode opcode = get_ue_golomb_31(gb);
+            opcode = get_ue_golomb_31(gb);
             if (opcode > (unsigned) MMCO_LONG) {
                 av_log(logctx, AV_LOG_ERROR,
                        "illegal memory management control operation %d\n",
--- a/ffmpeg/libavcodec/hevcdec.c
+++ b/ffmpeg/libavcodec/hevcdec.c
@@ -157,6 +157,12 @@
     uint8_t chroma_weight_l1_flag[16];
     int luma_log2_weight_denom;

+    const unsigned refs_l0 = s->sh.nb_refs[L0];
+    const unsigned refs_l1 = s->sh.nb_refs[L1];
+    if (refs_l0 > FF_ARRAY_ELEMS(luma_weight_l0_flag) ||
+        (s->sh.slice_type == HEVC_SLICE_B && refs_l1 > FF_ARRAY_ELEMS(luma_weight_l1_flag)))
+        return AVERROR_INVALIDDATA;
+
     luma_log2_weight_denom = get_ue_golomb_long(gb);
     if (luma_log2_weight_denom < 0 || luma_log2_weight_denom > 7) {
         av_log(s->avctx, AV_LOG_ERROR, "luma_log2_weight_denom %d is invalid\n", luma_log2_weight_denom);
@@ -172,7 +178,7 @@
         s->sh.chroma_log2_weight_denom = chroma_log2_weight_denom;
     }

-    for (i = 0; i < s->sh.nb_refs[L0]; i++) {
+    for (i = 0; i < refs_l0; i++) {
         luma_weight_l0_flag[i] = get_bits1(gb);
         if (!luma_weight_l0_flag[i]) {
             s->sh.luma_weight_l0[i] = 1 << s->sh.luma_log2_weight_denom;
@@ -180,13 +186,13 @@
         }
     }
     if (s->ps.sps->chroma_format_idc != 0) {
-        for (i = 0; i < s->sh.nb_refs[L0]; i++)
+        for (i = 0; i < refs_l0; i++)
             chroma_weight_l0_flag[i] = get_bits1(gb);
     } else {
-        for (i = 0; i < s->sh.nb_refs[L0]; i++)
+        for (i = 0; i < refs_l0; i++)
             chroma_weight_l0_flag[i] = 0;
     }
-    for (i = 0; i < s->sh.nb_refs[L0]; i++) {
+    for (i = 0; i < refs_l0; i++) {
         if (luma_weight_l0_flag[i]) {
             int delta_luma_weight_l0 = get_se_golomb(gb);
             if ((int8_t)delta_luma_weight_l0 != delta_luma_weight_l0)
@@ -216,7 +222,7 @@
         }
     }
     if (s->sh.slice_type == HEVC_SLICE_B) {
-        for (i = 0; i < s->sh.nb_refs[L1]; i++) {
+        for (i = 0; i < refs_l1; i++) {
             luma_weight_l1_flag[i] = get_bits1(gb);
             if (!luma_weight_l1_flag[i]) {
                 s->sh.luma_weight_l1[i] = 1 << s->sh.luma_log2_weight_denom;
@@ -224,13 +230,13 @@
             }
         }
         if (s->ps.sps->chroma_format_idc != 0) {
-            for (i = 0; i < s->sh.nb_refs[L1]; i++)
+            for (i = 0; i < refs_l1; i++)
                 chroma_weight_l1_flag[i] = get_bits1(gb);
         } else {
-            for (i = 0; i < s->sh.nb_refs[L1]; i++)
+            for (i = 0; i < refs_l1; i++)
                 chroma_weight_l1_flag[i] = 0;
         }
-        for (i = 0; i < s->sh.nb_refs[L1]; i++) {
+        for (i = 0; i < refs_l1; i++) {
             if (luma_weight_l1_flag[i]) {
                 int delta_luma_weight_l1 = get_se_golomb(gb);
                 if ((int8_t)delta_luma_weight_l1 != delta_luma_weight_l1)
--- a/ffmpeg/libavcodec/dct.h
+++ b/ffmpeg/libavcodec/dct.h
@@ -27,10 +27,10 @@
 #include <stddef.h>
 #include <stdint.h>

-void ff_j_rev_dct(int16_t *data);
-void ff_j_rev_dct4(int16_t *data);
-void ff_j_rev_dct2(int16_t *data);
-void ff_j_rev_dct1(int16_t *data);
+void ff_j_rev_dct(int16_t data[64]);
+void ff_j_rev_dct4(int16_t data[64]);
+void ff_j_rev_dct2(int16_t data[64]);
+void ff_j_rev_dct1(int16_t data[64]);
 void ff_jref_idct_put(uint8_t *dest, ptrdiff_t line_size, int16_t *block);
 void ff_jref_idct_add(uint8_t *dest, ptrdiff_t line_size, int16_t *block);

--- a/ffmpeg/libavcodec/vlc.c
+++ b/ffmpeg/libavcodec/vlc.c
@@ -359,6 +359,8 @@
                       unsigned* levelcnt, VLC_MULTI_ELEM info)
 {
     int max_symbols = VLC_MULTI_MAX_SYMBOLS >> is16bit;
+    if ((unsigned)curlevel >= (is16bit ? sizeof(info.val) / 2 : sizeof(info.val)))
+        return;
     for (int i = num-1; i >= max; i--) {
         for (int j = 0; j < 2; j++) {
             int newlimit, sym;
--- a/ffmpeg/libavutil/eval.c
+++ b/ffmpeg/libavutil/eval.c
@@ -516,10 +516,11 @@

 static AVExpr *make_eval_expr(int type, int value, AVExpr *p0, AVExpr *p1)
 {
+    AVExpr *e;
     int depth = FFMAX(p0->depth, p1->depth) + 1;
     if (depth > MAX_DEPTH)
         return NULL;
-    AVExpr *e = av_mallocz(sizeof(AVExpr));
+    e = av_mallocz(sizeof(AVExpr));
     if (!e)
         return NULL;
     e->type     =type   ;
--- a/ffmpeg/libswscale/utils.c
+++ b/ffmpeg/libswscale/utils.c
@@ -1287,6 +1287,7 @@
 {
     int i;
     int usesVFilter, usesHFilter;
+    int64_t lumXInc, lumYInc, chrXInc, chrYInc;
     int unscaled;
     SwsFilter dummyFilter = { NULL, NULL, NULL, NULL };
     int srcW              = c->srcW;
@@ -1384,8 +1385,8 @@
     if (!srcFilter)
         srcFilter = &dummyFilter;

-    int64_t lumXInc      = (((int64_t)srcW << 16) + (dstW >> 1)) / dstW;
-    int64_t lumYInc      = (((int64_t)srcH << 16) + (dstH >> 1)) / dstH;
+    lumXInc      = (((int64_t)srcW << 16) + (dstW >> 1)) / dstW;
+    lumYInc      = (((int64_t)srcH << 16) + (dstH >> 1)) / dstH;
     c->dstFormatBpp = av_get_bits_per_pixel(desc_dst);
     c->srcFormatBpp = av_get_bits_per_pixel(desc_src);
     c->vRounder     = 4 * 0x0001000100010001ULL;
@@ -1556,8 +1557,8 @@
     } else
         c->canMMXEXTBeUsed = 0;

-    int64_t chrXInc = (((int64_t)c->chrSrcW << 16) + (c->chrDstW >> 1)) / c->chrDstW;
-    int64_t chrYInc = (((int64_t)c->chrSrcH << 16) + (c->chrDstH >> 1)) / c->chrDstH;
+    chrXInc = (((int64_t)c->chrSrcW << 16) + (c->chrDstW >> 1)) / c->chrDstW;
+    chrYInc = (((int64_t)c->chrSrcH << 16) + (c->chrDstH >> 1)) / c->chrDstH;

     /* Match pixel 0 of the src to pixel 0 of dst and match pixel n-2 of src
      * to pixel n-2 of dst, but only for the FAST_BILINEAR mode otherwise do
@@ -1867,6 +1868,7 @@

     /* precalculate vertical scaler filter coefficients */
     {
+        int usecascade;
         const int filterAlign = X86_MMX(cpu_flags)     ? 2 :
                                 PPC_ALTIVEC(cpu_flags) ? 8 :
                                 have_neon(cpu_flags)   ? 2 : 1;
@@ -1878,7 +1880,7 @@
                        c->param,
                        get_local_pos(c, 0, 0, 1),
                        get_local_pos(c, 0, 0, 1));
-        int usecascade = (ret == RETCODE_USE_CASCADE);
+        usecascade = (ret == RETCODE_USE_CASCADE);
         if (ret < 0 && !usecascade)
             goto fail;
         if ((ret = initFilter(&c->vChrFilter, &c->vChrFilterPos, &c->vChrFilterSize,
--- a/ffmpeg/libavcodec/pthread_frame.c
+++ b/ffmpeg/libavcodec/pthread_frame.c
@@ -170,10 +170,10 @@
 static void thread_set_name(PerThreadContext *p)
 {
     AVCodecContext *avctx = p->avctx;
-    int idx = p - p->parent->threads;
+    unsigned idx = p - p->parent->threads;
     char name[16];

-    snprintf(name, sizeof(name), "av:%.7s:df%d", avctx->codec->name, idx);
+    snprintf(name, sizeof(name), "av:%.6s:df%u", avctx->codec->name, idx % 1000);

     ff_thread_setname(name);
 }
--- a/ffmpeg/libavutil/tx.c
+++ b/ffmpeg/libavutil/tx.c
@@ -283,7 +283,7 @@
      * ff_tx_init_subtx() call is made. */
     s->nb_sub = 0;
     s->opaque = NULL;
-    memset(s->fn, 0, sizeof(*s->fn));
+    memset(s->fn, 0, sizeof(s->fn));
 }

 void ff_tx_clear_ctx(AVTXContext *s)
--- a/zstandard/lib/legacy/zstd_v01.c
+++ b/zstandard/lib/legacy/zstd_v01.c
@@ -1486,7 +1486,7 @@
     const BYTE* ip = istart;
     BYTE* const ostart = (BYTE* const)dst;
     BYTE* const oend = ostart + maxDstSize;
-    blockProperties_t litbp;
+    blockProperties_t litbp = {0};

     size_t litcSize = ZSTDv01_getcBlockSize(src, srcSize, &litbp);
     if (ZSTDv01_isError(litcSize)) return litcSize;
@@ -1823,11 +1823,11 @@
     BYTE* const ostart = (BYTE* const)dst;
     BYTE* op = ostart;
     BYTE* const oend = ostart + maxDstSize;
-    size_t errorCode, dumpsLength;
+    size_t errorCode, dumpsLength = 0;
     const BYTE* litPtr = litStart;
     const BYTE* const litEnd = litStart + litSize;
-    int nbSeq;
-    const BYTE* dumps;
+    int nbSeq = 0;
+    const BYTE* dumps = NULL;
     U32* DTableLL = dctx->LLTable;
     U32* DTableML = dctx->MLTable;
     U32* DTableOffb = dctx->OffTable;
@@ -1915,7 +1915,7 @@
     size_t remainingSize = srcSize;
     U32 magicNumber;
     size_t errorCode=0;
-    blockProperties_t blockProperties;
+    blockProperties_t blockProperties = {0};

     /* Frame Header */
     if (srcSize < ZSTD_frameHeaderSize+ZSTD_blockHeaderSize) return ERROR(srcSize_wrong);
@@ -1983,7 +1983,7 @@
     size_t remainingSize = srcSize;
     size_t nbBlocks = 0;
     U32 magicNumber;
-    blockProperties_t blockProperties;
+    blockProperties_t blockProperties = {0};

     /* Frame Header */
     if (srcSize < ZSTD_frameHeaderSize+ZSTD_blockHeaderSize) {
--- a/soundtouch-2.4.1/CMakeLists.txt
+++ b/soundtouch-2.4.1/CMakeLists.txt
@@ -45,2 +45,6 @@
 target_compile_definitions(SoundTouch PRIVATE ${COMPILE_DEFINITIONS})
 target_compile_options(SoundTouch PRIVATE ${COMPILE_OPTIONS})
+if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86|i.86|x86_64)$" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
+  set_property(SOURCE source/SoundTouch/sse_optimized.cpp APPEND PROPERTY COMPILE_OPTIONS -msse)
+endif()
+
--- a/protobuf-3.3.0/cmake/CMakeLists.txt
+++ b/protobuf-3.3.0/cmake/CMakeLists.txt
@@ -1,5 +1,5 @@
 # Minimum CMake required
-cmake_minimum_required(VERSION 2.8.12)
+cmake_minimum_required(VERSION 2.8.12...3.5)

 if(protobuf_VERBOSE)
   message(STATUS "Protocol Buffers Configuring...")
]==])
    execute_process(COMMAND patch -p1 --batch -i "${patch_file}"
        WORKING_DIRECTORY "${VENDOR_SOURCE}" RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "Could not apply compatibility changes to the extracted vendor sources")
    endif()
    return()
endif()
if(LUMA_VENDOR_SOURCES)
    cmake_minimum_required(VERSION 3.15)
    project(LumaVendor LANGUAGES C CXX)
    file(WRITE "${CMAKE_BINARY_DIR}/ar" "${CMAKE_AR}")
    file(WRITE "${CMAKE_BINARY_DIR}/ranlib" "${CMAKE_RANLIB}")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        file(WRITE "${CMAKE_BINARY_DIR}/nm" "${CMAKE_NM}")
        file(WRITE "${CMAKE_BINARY_DIR}/strip" "${CMAKE_STRIP}")
    endif()
    # Keep the kit's compiler, sysroot, target triple and architecture flags for
    # upstream's Make/configure builds as well as CMake-built libraries.
    file(WRITE "${CMAKE_BINARY_DIR}/probe.c" "int c_probe(void) { return 0; }")
    file(WRITE "${CMAKE_BINARY_DIR}/probe.cpp" "int cxx_probe() { return 0; }")
    add_library(KitProbe OBJECT "${CMAKE_BINARY_DIR}/probe.c" "${CMAKE_BINARY_DIR}/probe.cpp")
    add_library(kissfft STATIC "${LUMA_VENDOR_SOURCES}/kissfft/kiss_fft.c" "${LUMA_VENDOR_SOURCES}/kissfft/kiss_fftr.c")
    target_compile_definitions(kissfft PUBLIC kiss_fft_scalar=double)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "")
    set(SOUNDSTRETCH OFF CACHE BOOL "")
    set(NEON OFF CACHE BOOL "")
    add_subdirectory("${LUMA_VENDOR_SOURCES}/soundtouch-2.4.1" soundtouch-build EXCLUDE_FROM_ALL)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(soundtouch_wrapper_type SHARED)
    else()
        set(soundtouch_wrapper_type STATIC)
    endif()
    add_library(SoundTouchDLL ${soundtouch_wrapper_type} "${LUMA_VENDOR_SOURCES}/soundtouch-2.4.1/source/SoundTouchDLL/SoundTouchDLL.cpp")
    target_link_libraries(SoundTouchDLL PRIVATE SoundTouch)
    set_target_properties(SoundTouchDLL PROPERTIES CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD 11)
    set(protobuf_BUILD_TESTS OFF CACHE BOOL "")
    add_subdirectory("${LUMA_VENDOR_SOURCES}/protobuf-3.3.0/cmake" protobuf-build EXCLUDE_FROM_ALL)
    set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "")
    set(ZSTD_BUILD_SHARED OFF CACHE BOOL "")
    set(ZSTD_BUILD_TESTS OFF CACHE BOOL "")
    add_subdirectory("${LUMA_VENDOR_SOURCES}/zstandard/build/cmake" zstd-build EXCLUDE_FROM_ALL)
    set(ENABLE_PROGRAMS OFF CACHE BOOL "")
    set(ENABLE_TESTING OFF CACHE BOOL "")
    add_subdirectory("${LUMA_VENDOR_SOURCES}/mbedtls" mbed-build EXCLUDE_FROM_ALL)
    return()
endif()

#设置CMAKE最低版本
CMAKE_MINIMUM_REQUIRED(VERSION 3.10.1)
SET(CMAKE_CXX_STANDARD 11)

SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC")
SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fPIC")

#SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -finput-charset='gb2312'")
#SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -finput-charset='gb2312'")

if(${DEBUGRELEASE} STREQUAL "debug")
#设置项目名称
SET(PROJECT_NAME LumaPlayerd)
SET(CMAKE_CXX_FLAGS_DEBUG "$ENV{CXXFLAGS} -Wl,-rpath=. -O0 -g -ggdb ")
SET(CMAKE_BUILD_TYPE "Debug")
elseif(${DEBUGRELEASE} STREQUAL "release")
#设置项目名称
SET(PROJECT_NAME LumaPlayer)
SET(CMAKE_CXX_FLAGS_RELEASE "$ENV{CXXFLAGS} -Wl,-rpath=. -O2 -g")
SET(CMAKE_BUILD_TYPE "Release")
endif()

if(${BIT} STREQUAL "32")
    MESSAGE(STATUS "using 32bits (x86)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m32")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m32")
    SET(QT5_GCC "$ENV{QT5GCC32}")
elseif(${BIT} STREQUAL "64")
    MESSAGE(STATUS "using 64bits (x86_64)")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -m64")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -m64")
    SET(QT5_GCC "$ENV{QT5GCC64}")
elseif(${BIT} STREQUAL "arm32")
    MESSAGE(STATUS "using arm32 (armhf)")
    SET(QT5_GCC "$ENV{QT5GCCARM32}")
    SET(CMAKE_C_COMPILER "arm-linux-gnueabihf-gcc")
    SET(CMAKE_CXX_COMPILER "arm-linux-gnueabihf-g++")
elseif(${BIT} STREQUAL "arm64")
    MESSAGE(STATUS "using arm64 (aarch64)")
    SET(QT5_GCC "$ENV{QT5GCCARM64}")
    SET(CMAKE_C_COMPILER "aarch64-linux-gnu-gcc")
    SET(CMAKE_CXX_COMPILER "aarch64-linux-gnu-g++")
else()
    MESSAGE(FATAL_ERROR "Unknown BIT value: ${BIT}. Please set BIT to '32', '64', 'arm32', or 'arm64'")
endif()

#建立项目
PROJECT(${PROJECT_NAME})

if(NOT SDK_ROOT)
    set(SDK_ROOT "$ENV{CLOUD_REBUILD_SDK_ROOT}")
endif()
if(NOT SDK_ROOT)
    get_filename_component(SDK_ROOT "${PROJECT_SOURCE_DIR}/../../.." ABSOLUTE)
endif()
get_filename_component(SDK_ROOT "${SDK_ROOT}" ABSOLUTE)


#MESSAGE("PROJECT_SOURCE_DIR = ${PROJECT_SOURCE_DIR}")
#${PROJECT_SOURCE_DIR}="xueyelingshuang/src/LumaPlayer/LumaPlayer"
SET(EXECUTABLE_OUTPUT_PATH ${SDK_ROOT}/lib/)
#SET(LIBRARY_OUTPUT_PATH ${SDK_ROOT}/lib/)

#添加包含目录
INCLUDE_DIRECTORIES(${SDK_ROOT}/include/)

#添加库目录
LINK_DIRECTORIES(${SDK_ROOT}/lib/)

SET(CMAKE_INCLUDE_CURRENT_DIR ON) 

#添加QT库
SET(CMAKE_AUTOMOC ON)
SET(CMAKE_AUTORCC ON)
SET(CMAKE_AUTOUIC ON)

SET(Qt5_DIR "${QT5_GCC}/lib/cmake/Qt5")

INCLUDE_DIRECTORIES("${QT5_GCC}/include/")

#添加Qt依赖库
SET(QTRELY Widgets;Core;Gui;Multimedia;Qml;Quick)

list(APPEND QTRELYLIST ${QTRELY})
foreach (EVERYQTRELY ${QTRELYLIST})
SET(Qt5${EVERYQTRELY}_DIR "${QT5_GCC}/lib/cmake/Qt5${EVERYQTRELY}")
FIND_PACKAGE(Qt5${EVERYQTRELY})
INCLUDE_DIRECTORIES("${QT5_GCC}/include/Qt${EVERYQTRELY}/")
endforeach ()

#查找当前文件夹中的所有源代码文件，也可以通过Set命令将所有文件设置为一个变量
AUX_SOURCE_DIRECTORY("${PROJECT_SOURCE_DIR}/" DIR_SRCS)
#查找当前文件夹中所有的ui文件
FILE(GLOB UI_FILES "${PROJECT_SOURCE_DIR}/*.ui")
#转换UI文件
QT5_WRAP_UI(WRAP_FILES ${UI_FILES})
#设置qrc
SET(RCC_FILES "${PROJECT_SOURCE_DIR}/LumaPlayer.qrc")

#编译可执行程序
ADD_EXECUTABLE(${PROJECT_NAME} ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES})
SET(LUMA_OUTPUT_NAME "${PROJECT_NAME}1.1")
SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${LUMA_OUTPUT_NAME}")
##如果要生成静态链接库
##ADD_LIBRARY(${PROJECT_NAME} STATIC ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
##如果要生成动态链接库
##ADD_LIBRARY(${PROJECT_NAME} SHARED ${DIR_SRCS} ${RCC_FILES} ${WRAP_FILES)
foreach (EVERYQTRELY ${QTRELYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} "${QT5_GCC}/lib/libQt5${EVERYQTRELY}.so")
endforeach ()

#添加库
list(APPEND LIBRARYLIST ${LIBRARIESRELY})
IF(UNIX)
    SET(LUMAPLAYER_LIB_SUFFIX "")
    IF(DEBUGRELEASE STREQUAL "debug")
        SET(LUMAPLAYER_LIB_SUFFIX "d")
    ENDIF()
    IF(APPLE)
        LIST(APPEND LIBRARYLIST "libAccount${LUMAPLAYER_LIB_SUFFIX}.dylib" "libNetSender${LUMAPLAYER_LIB_SUFFIX}.dylib" "libNetInterface${LUMAPLAYER_LIB_SUFFIX}.dylib")
    ELSE()
        LIST(APPEND LIBRARYLIST "libAccount${LUMAPLAYER_LIB_SUFFIX}.so" "libNetSender${LUMAPLAYER_LIB_SUFFIX}.so" "libNetInterface${LUMAPLAYER_LIB_SUFFIX}.so")
    ENDIF()
    IF(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        FOREACH(component CDump CStringManager CSystem CTaskThreadManager DialogManager
                LogManager LumaPlayerCore QssString QtControls Semaphore)
            LIST(APPEND LIBRARYLIST "lib${component}${LUMAPLAYER_LIB_SUFFIX}.so")
        ENDFOREACH()
    ENDIF()
    LIST(REMOVE_DUPLICATES LIBRARYLIST)
ENDIF()
foreach (EVERYLIBRARY ${LIBRARYLIST})
TARGET_LINK_LIBRARIES(${PROJECT_NAME} ${SDK_ROOT}/lib/${EVERYLIBRARY})
endforeach ()

# Generate native desktop icons from the single PNG source.
IF(APPLE OR UNIX)
    FIND_PROGRAM(LUMAPLAYER_ICON_SHELL sh)
    IF(NOT LUMAPLAYER_ICON_SHELL)
        MESSAGE(FATAL_ERROR "sh is required to generate application icons")
    ENDIF()
    SET(LUMAPLAYER_ICON_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/res/LumaPlayer.png")
    SET(LUMAPLAYER_ICON_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/LumaPlayerIcon.sh")
    SET(LUMAPLAYER_ICON_DIR "${CMAKE_CURRENT_BINARY_DIR}/native-icons")
    IF(APPLE)
        SET(LUMAPLAYER_ICON_FORMAT ICNS)
        SET(LUMAPLAYER_NATIVE_ICON "${LUMAPLAYER_ICON_DIR}/LumaPlayer.icns")
        SET(LUMAPLAYER_ICON_OUTPUTS "${LUMAPLAYER_NATIVE_ICON}")
    ELSE()
        SET(LUMAPLAYER_ICON_FORMAT PNG)
        SET(LUMAPLAYER_NATIVE_ICON "${LUMAPLAYER_ICON_DIR}/${LUMA_OUTPUT_NAME}.png")
        SET(LUMAPLAYER_ICON_OUTPUTS "${LUMAPLAYER_NATIVE_ICON}"
            "${LUMAPLAYER_ICON_DIR}/${LUMA_OUTPUT_NAME}.desktop")
    ENDIF()
    ADD_CUSTOM_COMMAND(OUTPUT ${LUMAPLAYER_ICON_OUTPUTS}
        COMMAND "${LUMAPLAYER_ICON_SHELL}" "${LUMAPLAYER_ICON_SCRIPT}"
            --source "${LUMAPLAYER_ICON_SOURCE}" --output "${LUMAPLAYER_NATIVE_ICON}"
            --format ${LUMAPLAYER_ICON_FORMAT} --name "${LUMA_OUTPUT_NAME}"
        DEPENDS "${LUMAPLAYER_ICON_SOURCE}" "${LUMAPLAYER_ICON_SCRIPT}"
        VERBATIM)
    ADD_CUSTOM_TARGET(${PROJECT_NAME}_icon DEPENDS ${LUMAPLAYER_ICON_OUTPUTS})
    ADD_DEPENDENCIES(${PROJECT_NAME} ${PROJECT_NAME}_icon)
    IF(APPLE)
        SET_SOURCE_FILES_PROPERTIES("${LUMAPLAYER_NATIVE_ICON}" PROPERTIES
            GENERATED TRUE MACOSX_PACKAGE_LOCATION Resources)
        TARGET_SOURCES(${PROJECT_NAME} PRIVATE "${LUMAPLAYER_NATIVE_ICON}")
        SET_TARGET_PROPERTIES(${PROJECT_NAME} PROPERTIES
            MACOSX_BUNDLE TRUE MACOSX_BUNDLE_ICON_FILE LumaPlayer.icns)
    ELSE()
        INSTALL(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION bin)
        INSTALL(FILES "${LUMAPLAYER_NATIVE_ICON}" DESTINATION share/pixmaps)
        INSTALL(FILES "${LUMAPLAYER_ICON_DIR}/${LUMA_OUTPUT_NAME}.desktop"
            DESTINATION share/applications)
    ENDIF()
ENDIF()

# Keep packaging inputs beside the product only after a successful build.
SET(LUMAPLAYER_PACKAGE_DIR "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
IF(APPLE)
    SET(LUMAPLAYER_PACKAGE_DIR "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}>/..")
ENDIF()
SET_PROPERTY(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS
    "${PROJECT_SOURCE_DIR}/setup.sh" "${PROJECT_SOURCE_DIR}/LumaPlayer.iss")
ADD_CUSTOM_COMMAND(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${PROJECT_SOURCE_DIR}/setup.sh" "${LUMAPLAYER_PACKAGE_DIR}/setup.sh"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${PROJECT_SOURCE_DIR}/LumaPlayer.iss" "${LUMAPLAYER_PACKAGE_DIR}/LumaPlayer.iss"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${PROJECT_SOURCE_DIR}/../../../common/LumaPlayer/res"
        "${LUMAPLAYER_PACKAGE_DIR}/res"
    COMMENT "Copying LumaPlayer packaging inputs to the output directory"
    VERBATIM)
IF(UNIX AND NOT APPLE)
    ADD_CUSTOM_COMMAND(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${PROJECT_SOURCE_DIR}/res/LumaPlayer.png"
            "${LUMAPLAYER_PACKAGE_DIR}/LumaPlayer.png"
        VERBATIM)
ENDIF()

# 32-bit ARM may implement 64-bit atomics through the target libatomic.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND
    (BIT MATCHES "^arm" OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|ARM|aarch64|AARCH64)"))
    target_link_libraries(${PROJECT_NAME} atomic)
endif()
