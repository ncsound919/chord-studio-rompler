# Embeds the shared React bundle into a plugin target.
#
# Usage:
#   include("${CMAKE_CURRENT_SOURCE_DIR}/../shared/webui/WebUi.cmake")
#   chordstudio_embed_webui(MyPluginWebUI MyNamespace MyPluginWebUI.h)
#   target_link_libraries(MyPlugin PRIVATE MyPluginWebUI)
#
# The bundle is built once from plugins/shared/webui. Node may be unavailable
# on a build machine that already has dist/, so the npm step only runs when the
# bundle is missing.

function(chordstudio_embed_webui target namespace header)
    set(webui_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(webui_dist "${webui_dir}/dist")

    if(NOT EXISTS "${webui_dist}/index.html")
        if(NOT EXISTS "${webui_dir}/node_modules")
            if(WIN32)
                find_program(NPM_EXECUTABLE NAMES npm.cmd npm)
            else()
                find_program(NPM_EXECUTABLE NAMES npm npm.cmd)
            endif()

            if(NOT NPM_EXECUTABLE)
                message(FATAL_ERROR
                    "The shared React UI is not built and npm was not found.\n"
                    "Run 'npm ci && npm run build' in ${webui_dir}.")
            endif()

            execute_process(COMMAND "${NPM_EXECUTABLE}" ci --no-audit --no-fund
                            WORKING_DIRECTORY "${webui_dir}" RESULT_VARIABLE cs_npm_install)

            if(NOT cs_npm_install EQUAL 0)
                message(FATAL_ERROR "npm ci failed in ${webui_dir}")
            endif()
        endif()

        # Prefer the Vite CLI directly: npm 11 can mangle the node path through
        # the generated .bin shim on this machine.
        find_program(NODE_EXECUTABLE NAMES node)

        if(NOT NODE_EXECUTABLE)
            message(FATAL_ERROR "Node.js was not found; cannot build ${webui_dir}.")
        endif()

        execute_process(COMMAND "${NODE_EXECUTABLE}" "${webui_dir}/node_modules/vite/bin/vite.js" build
                        WORKING_DIRECTORY "${webui_dir}" RESULT_VARIABLE cs_npm_build)

        if(NOT cs_npm_build EQUAL 0)
            message(FATAL_ERROR "Vite build failed in ${webui_dir}")
        endif()
    endif()

    file(GLOB_RECURSE cs_webui_files CONFIGURE_DEPENDS "${webui_dist}/*")
    list(FILTER cs_webui_files EXCLUDE REGEX "\\.map$")

    juce_add_binary_data(${target}
        NAMESPACE ${namespace}
        HEADER_NAME ${header}
        SOURCES ${cs_webui_files})
endfunction()
