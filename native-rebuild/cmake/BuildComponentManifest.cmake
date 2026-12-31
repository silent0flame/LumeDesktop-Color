# Bind the archive entry point to this build, including both helper architectures.
# Use the plugin's build output, not a previously staged wallpaper-runtime folder.
set(entries "")
foreach(relative IN ITEMS verseGlass.dll verseIconHost.exe verseMusicHost.exe
    verseMinimizeHost32.exe verseMinimizeHost64.exe verseMinimizeHook32.dll
    verseMinimizeHook64.dll WebView2Loader.dll wallpaper-runtime/lume-mpv-stream.dll)
  if(relative STREQUAL "wallpaper-runtime/lume-mpv-stream.dll")
    set(path "${STREAM_PLUGIN}")
  else()
    set(path "${ROOT}/${relative}")
  endif()
  file(SIZE "${path}" bytes)
  file(SHA256 "${path}" digest)
  string(APPEND entries "    {L\"${relative}\", ${bytes}ULL, \"${digest}\"},\n")
endforeach()
set(header "${ROOT}/generated/verse_component_manifest.h")
file(WRITE "${header}.tmp" "${entries}")
file(COPY_FILE "${header}.tmp" "${header}" ONLY_IF_DIFFERENT)
file(REMOVE "${header}.tmp")
