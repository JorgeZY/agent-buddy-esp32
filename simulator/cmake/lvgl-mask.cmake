# LVGL 9.2.2 casts five typed functions to lv_draw_sw_mask_xcb_t, then
# calls them through an incompatible pointer. Adapt only this translation
# unit in the build tree. The Arduino build consumes the same generated file.
set(mask_dir "${lvgl_SOURCE_DIR}/src/draw/sw")
set(mask_orig "${mask_dir}/lv_draw_sw_mask.c")
set(mask_fixed "${CMAKE_CURRENT_BINARY_DIR}/lv_draw_sw_mask.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${mask_orig}")
file(READ "${mask_orig}" mask)
string(SHA256 mask_hash "${mask}")
if(NOT mask_hash STREQUAL "7baf2a218fad9543fda5f6fecd67d508b03ef6d9fe1268898b9a0aeb448248ca")
  message(FATAL_ERROR "Recheck LVGL mask callbacks against the pinned v9.2.2 source")
endif()

foreach(kind line radius angle fade map)
  set(fn "lv_draw_mask_${kind}")
  set(proto "lv_draw_sw_mask_${kind}_param_t * param);")
  # The adapter has the exact callback type. C converts the context pointer
  # to the original parameter type at the direct call below.
  string(REPLACE "${proto}" "${proto}
static lv_draw_sw_mask_res_t LV_ATTRIBUTE_FAST_MEM ${fn}_cb(
    lv_opa_t * buf, int32_t x, int32_t y, int32_t len, void * ctx)
{
    return ${fn}(buf, x, y, len, ctx);
}" mask "${mask}")
  string(REPLACE "(lv_draw_sw_mask_xcb_t)${fn};" "${fn}_cb;" mask "${mask}")
endforeach()

file(CONFIGURE OUTPUT "${mask_fixed}" CONTENT "@mask@" @ONLY NEWLINE_STYLE UNIX)
set_source_files_properties("${mask_orig}" TARGET_DIRECTORY lvgl PROPERTIES HEADER_FILE_ONLY ON)
set_source_files_properties("${mask_fixed}" TARGET_DIRECTORY lvgl PROPERTIES INCLUDE_DIRECTORIES "${mask_dir}")
target_sources(lvgl PRIVATE "${mask_fixed}")
