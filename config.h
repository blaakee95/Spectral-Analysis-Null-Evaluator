// iPlug2 plugin configuration for SANE.
// PLUG_UNIQUE_ID and PLUG_MFR_ID are FINAL (settled 2026-11-28): never change them. Hosts use them
// to identify the plugin in saved projects, and the VST3 class ID is built from them
// (F2AEE70D00DE4F4E 'BE95' 'Sane'). PLUG_MFR is effectively permanent too. See
// .dev/docs/release-checklist.md.

#define PLUG_NAME "SANE"
#define PLUG_MFR "blaakee95"
#define PLUG_VERSION_HEX 0x00000102
#define PLUG_VERSION_STR "0.1.2"
// Shown after the version in the editor's header ("v0.1.0 beta"). Builds are told apart by the version:
// bump the patch here and in CMakeLists.txt for every build that leaves the VM. "" for a final release.
#define SANE_BUILD_LABEL "beta"
#define PLUG_UNIQUE_ID 'Sane'
#define PLUG_MFR_ID 'BE95'
#define PLUG_URL_STR "https://github.com/blaakee95/Spectral-Analysis-Null-Evaluator"
#define PLUG_EMAIL_STR ""
#define PLUG_COPYRIGHT_STR "Copyright (c) 2026 Blake Edens. MIT License."
#define PLUG_CLASS_NAME SANE

#define BUNDLE_NAME "SANE"
#define BUNDLE_MFR "blaakee95"
#define BUNDLE_DOMAIN "io.github"

#define SHARED_RESOURCES_SUBPATH "SANE"

// Main input = summed stems, second input bus = reference (sidechain).
// "2.2-2": stereo main + stereo sidechain in, stereo out. Also allow running without a sidechain.
#define PLUG_CHANNEL_IO "\
1-1 \
1.1-1 \
2-2 \
2.2-2"

#define PLUG_LATENCY 0
#define PLUG_TYPE 0
#define PLUG_DOES_MIDI_IN 0
#define PLUG_DOES_MIDI_OUT 0
#define PLUG_DOES_MPE 0
#define PLUG_DOES_STATE_CHUNKS 0
#define PLUG_HAS_UI 1
#define PLUG_WIDTH 900
#define PLUG_HEIGHT 650
#define PLUG_FPS 60
#define PLUG_SHARED_RESOURCES 0
#define PLUG_HOST_RESIZE 0

#define AUV2_ENTRY SANE_Entry
#define AUV2_ENTRY_STR "SANE_Entry"
#define AUV2_FACTORY SANE_Factory
#define AUV2_VIEW_CLASS SANE_View
#define AUV2_VIEW_CLASS_STR "SANE_View"

#define AAX_TYPE_IDS 'SAN1', 'SAN2'
#define AAX_TYPE_IDS_AUDIOSUITE 'SNA1', 'SNA2'
#define AAX_PLUG_MFR_STR "SANE"
#define AAX_PLUG_NAME_STR "SANE\nSANE"
#define AAX_PLUG_CATEGORY_STR "Effect"
#define AAX_DOES_AUDIOSUITE 0

#define VST3_SUBCATEGORY "Fx|Analyzer"

#define APP_NUM_CHANNELS 2
#define APP_N_VECTOR_WAIT 0
#define APP_MULT 1
#define APP_COPY_AUV3 0
#define APP_SIGNAL_VECTOR_SIZE 64

#define ROBOTO_FN "Roboto-Regular.ttf"
