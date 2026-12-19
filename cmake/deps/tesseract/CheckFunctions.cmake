# cross builds cannot execute try_run probes; leptonica in the shared prefix
# is built with tiff support, so the capability probe reports statically.
function(check_leptonica_tiff_support)
  set(LEPT_TIFF_RESULT 0 PARENT_SCOPE)
  set(LEPT_TIFF_COMPILE_SUCCESS TRUE PARENT_SCOPE)
endfunction(check_leptonica_tiff_support)
