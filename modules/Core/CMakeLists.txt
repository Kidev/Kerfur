# SPDX-FileCopyrightText: 2026 Alexandre 'kidev' Poumaroux
# SPDX-License-Identifier: AGPL-3.0-or-later

# Qt's resource helpers special-case a target named Core as QtCore and skip the
# link to its init objects, so the target keeps a prefix the URI does not.
set(CORE_MODULE KerfurCore)

qt_add_library(${CORE_MODULE} STATIC)

qt_add_qml_module(
    ${CORE_MODULE}
    URI "Core"
    VERSION 1.0
    SOURCES src/accelerator.cpp
            src/accelerator.h
            src/queuestatssource.cpp
            src/queuestatssource.h
            src/modeldirectory.cpp
            src/modeldirectory.h
            src/identitydirectory.cpp
            src/identitydirectory.h
            src/identityregistry.cpp
            src/identityregistry.h
            src/identitylibrary.cpp
            src/identitylibrary.h
            src/wavfile.cpp
            src/wavfile.h
            src/voiceplayer.cpp
            src/voiceplayer.h
            src/meowlibrary.cpp
            src/meowlibrary.h
            src/imagelibrary.cpp
            src/imagelibrary.h
            src/webfolder.cpp
            src/webfolder.h
            src/browserfile.cpp
            src/browserfile.h
            src/assetsearch.cpp
            src/assetsearch.h
            src/capturepermission.cpp
            src/capturepermission.h
            src/settingspath.cpp
            src/settingspath.h
            src/session.cpp
            src/session.h
            src/boundedqueue.h
            src/perceptiontypes.cpp
            src/perceptiontypes.h
            src/peoplemodel.cpp
            src/peoplemodel.h
            src/worldmodel.cpp
            src/worldmodel.h
            src/perceptionpipe.cpp
            src/perceptionpipe.h
            src/resourcemonitor.cpp
            src/resourcemonitor.h
            src/propertysynchronizer.cpp
            src/propertysynchronizer.h
            src/absenceclock.cpp
            src/absenceclock.h
            src/greeter.cpp
            src/greeter.h
            src/remotecontrol.cpp
            src/remotecontrol.h
            src/streamformat.cpp
            src/streamformat.h
            src/feedstream.cpp
            src/feedstream.h
)

target_link_libraries(${CORE_MODULE} PUBLIC Qt6::Core Qt6::Gui Qt6::Qml)

# VoicePlayer plays through the browser on the web build.
if (NOT EMSCRIPTEN)
    target_link_libraries(${CORE_MODULE} PRIVATE Qt6::Multimedia)
endif ()

# Remote commands listen on a Unix socket. PUBLIC so that the executable sees
# the definition and offers its client option.
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(${CORE_MODULE} PRIVATE Qt6::Network)
    target_compile_definitions(${CORE_MODULE} PUBLIC KERFUR_HAS_REMOTE)
endif ()

# The browser's file picker is Qt's private QWasmLocalFileAccess.
if (EMSCRIPTEN)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
    target_link_libraries(${CORE_MODULE} PRIVATE Qt6::GuiPrivate)
endif ()

# PUBLIC so that consumers and the test tree can include these headers by their
# bare name, which is how every file in this module refers to its neighbours.
target_include_directories(${CORE_MODULE} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
