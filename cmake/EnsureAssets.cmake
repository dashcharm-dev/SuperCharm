# Verify assets/manifest.json entries against the local cache directory. Missing
# or corrupted files trigger a fetch when SUPERCHARM_AI_STUDIO_REPO is set.

function(supercharm_verify_asset cache_dir rel_path expected_size
         expected_sha256 result_var)
  set(path "${cache_dir}/${rel_path}")
  if(NOT EXISTS "${path}")
    set(${result_var}
        FALSE
        PARENT_SCOPE)
    return()
  endif()
  file(SIZE "${path}" actual_size)
  if(NOT actual_size EQUAL expected_size)
    set(${result_var}
        FALSE
        PARENT_SCOPE)
    return()
  endif()
  file(SHA256 "${path}" actual_sha256)
  if(NOT actual_sha256 STREQUAL expected_sha256)
    set(${result_var}
        FALSE
        PARENT_SCOPE)
    return()
  endif()
  set(${result_var}
      TRUE
      PARENT_SCOPE)
endfunction()

function(supercharm_ensure_assets manifest_path cache_dir remote_repo)
  if(NOT EXISTS "${manifest_path}")
    message(FATAL_ERROR "Asset manifest not found: ${manifest_path}")
  endif()
  file(READ "${manifest_path}" manifest_json)
  string(JSON asset_count ERROR_VARIABLE json_error LENGTH "${manifest_json}"
                                                           assets)
  if(json_error)
    message(FATAL_ERROR "Invalid asset manifest: ${json_error}")
  endif()

  set(missing_assets "")
  if(asset_count GREATER 0)
    math(EXPR last_index "${asset_count} - 1")
    foreach(index RANGE 0 ${last_index})
      string(
        JSON
        rel_path
        GET
        "${manifest_json}"
        assets
        ${index}
        path)
      string(
        JSON
        expected_size
        GET
        "${manifest_json}"
        assets
        ${index}
        size)
      string(JSON expected_sha256 GET "${manifest_json}" assets ${index} sha256)
      supercharm_verify_asset("${cache_dir}" "${rel_path}" "${expected_size}"
                              "${expected_sha256}" valid)
      if(NOT valid)
        list(APPEND missing_assets "${rel_path}")
      endif()
    endforeach()
  endif()

  if(NOT missing_assets)
    return()
  endif()

  if(NOT remote_repo)
    list(JOIN missing_assets ", " missing_text)
    message(
      FATAL_ERROR
        "Missing or invalid cached assets in ${cache_dir}: ${missing_text}. "
        "Copy them manually or set SUPERCHARM_AI_STUDIO_REPO.")
  endif()

  set(staging_dir "${CMAKE_BINARY_DIR}/supercharm_assets_staging")
  file(REMOVE_RECURSE "${staging_dir}")
  execute_process(
    COMMAND git clone --depth 1 "${remote_repo}" "${staging_dir}"
    RESULT_VARIABLE clone_result
    OUTPUT_VARIABLE clone_output
    ERROR_VARIABLE clone_error)
  if(NOT clone_result EQUAL 0)
    message(FATAL_ERROR "Failed to clone asset repository: ${clone_error}")
  endif()

  if(asset_count GREATER 0)
    math(EXPR last_index "${asset_count} - 1")
    foreach(index RANGE 0 ${last_index})
      string(
        JSON
        rel_path
        GET
        "${manifest_json}"
        assets
        ${index}
        path)
      string(
        JSON
        expected_size
        GET
        "${manifest_json}"
        assets
        ${index}
        size)
      string(JSON expected_sha256 GET "${manifest_json}" assets ${index} sha256)
      set(source_path "${staging_dir}/${rel_path}")
      set(dest_path "${cache_dir}/${rel_path}")
      supercharm_verify_asset("${staging_dir}" "${rel_path}" "${expected_size}"
                              "${expected_sha256}" valid)
      if(NOT valid)
        message(
          FATAL_ERROR "Asset failed verification after clone: ${rel_path}")
      endif()
      get_filename_component(dest_dir "${dest_path}" DIRECTORY)
      file(MAKE_DIRECTORY "${dest_dir}")
      file(COPY_FILE "${source_path}" "${dest_path}" ONLY_IF_DIFFERENT)
    endforeach()
  endif()
  file(REMOVE_RECURSE "${staging_dir}")
endfunction()

supercharm_ensure_assets(
  "${SUPERCHARM_ASSET_MANIFEST}" "${SUPERCHARM_ASSETS_DIR}"
  "${SUPERCHARM_AI_STUDIO_REPO}")
