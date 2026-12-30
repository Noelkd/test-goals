# Two changes to raylib 5.5 for Android, made right after it is fetched: it asks for OpenGL ES 2 even when built for 3, and
# it takes whatever window comes first, which on some phones is still the upright one from before the screen turned.
set(file "${CMAKE_CURRENT_SOURCE_DIR}/src/platforms/rcore_android.c")
if(NOT EXISTS "${file}")
  set(file "src/platforms/rcore_android.c")
endif()
file(READ "${file}" text)
if(text MATCHES "goal island")
  return()
endif()
function(change from to)
  string(FIND "${text}" "${from}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "rcore_android.c is not as expected: ${from}")
  endif()
  string(REPLACE "${from}" "${to}" out "${text}")
  set(text "${out}" PARENT_SCOPE)
endfunction()
change("EGL_CONTEXT_CLIENT_VERSION, 2," "EGL_CONTEXT_CLIENT_VERSION, 3,  // goal island")
change("        case APP_CMD_RESUME: break;
        case APP_CMD_INIT_WINDOW:
        {
            if (app->window != NULL)"
"        case APP_CMD_RESUME: break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_INIT_WINDOW:
        {
            // goal island: wait for the window to lie on its side, and leave one alone that is only resized
            const bool upright = (app->window != NULL) && (ANativeWindow_getWidth(app->window) < ANativeWindow_getHeight(app->window));
            if ((app->window != NULL) && (CORE.Window.ready? platform.contextRebindRequired : !upright))")
file(WRITE "${file}" "${text}")
