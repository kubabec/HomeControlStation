#ifndef RENDER_ROOMS_JS_H
#define RENDER_ROOMS_JS_H
#include <Arduino.h>
#if __has_include("generated/GeneratedDeviceWidgets.hpp")
#include "generated/GeneratedDeviceWidgets.hpp"
#else
#include "devices/fallback/DeviceWidgets.hpp"
#endif

/**
 * @file include/os/app/http/renderRoomsJS.h
 * @brief Dashboard shell that embeds the generated compile-time device widget bundle.
 *
 * Device widget functions and type dispatch are generated from device JSON descriptions. This file
 * contains only common room layout, status, and refresh behavior.
 */


const String renderRoomsJS = "\
<script>" + generatedDeviceWidgetsJs +
"\
let activeRoomRangePointer = null;\
let deferredRoomData = null;\
document.addEventListener('pointerdown', event => {\
    if (event.target.closest && event.target.closest('#rooms input[type=\"range\"]')) activeRoomRangePointer = event.pointerId;\
});\
function finishRoomRangeInteraction(event) {\
    if (event.pointerId !== activeRoomRangePointer) return;\
    activeRoomRangePointer = null;\
    setTimeout(() => {\
        if (activeRoomRangePointer === null && deferredRoomData !== null) {\
            const data = deferredRoomData;\
            deferredRoomData = null;\
            renderRooms(data);\
        }\
    }, 0);\
}\
document.addEventListener('pointerup', finishRoomRangeInteraction);\
document.addEventListener('pointercancel', finishRoomRangeInteraction);\
function generateCommonDevInterface(deviceContainer, deviceId, deviceName, status) {\
    const loadingOverlay = document.createElement('div');\
    loadingOverlay.className = 'loading-overlay';\
    loadingOverlay.style.display = 'none';\
    const spinner = document.createElement('div');\
    spinner.className = 'spinner';\
    loadingOverlay.appendChild(spinner);\
    deviceContainer.appendChild(loadingOverlay);\
\
    const header = document.createElement('div');\
    header.className = 'header';\
    header.textContent = `${deviceName}`;\
    deviceContainer.appendChild(header);\
\
    const statusLight = document.createElement('div');\
    statusLight.className = `status-light ${status}`;\
    statusLight.id = `statusLight${deviceId}`;\
    deviceContainer.appendChild(statusLight);\
}\
function renderRooms(data) {\
    if (activeRoomRangePointer !== null) { deferredRoomData = data; return; }\
    deferredRoomData = null;\
    const roomsContainer = document.getElementById('rooms');\
    const scrollX = window.scrollX, scrollY = window.scrollY;\
    const rooms = document.createDocumentFragment();\
\
    for (const [roomId, devices] of Object.entries(data)) {\
        var anyOn = false;\
        const roomContainer = document.createElement('div');\
        roomContainer.className = 'room-container';\
\
        const roomHeader = document.createElement('div');\
        roomHeader.className = 'room-header';\
        roomHeader.textContent = `${roomId}`;\
        roomContainer.appendChild(roomHeader);\
        const toglContainer = document.createElement('div');\
        toglContainer.className = 'toggler-container';\
        const roomtoggle = document.createElement('div');\
        roomtoggle.classList.add('switch');\
        const thumb = document.createElement('div');\
        thumb.classList.add('thumb');\
        roomtoggle.appendChild(thumb);\
        roomtoggle.addEventListener('click', () => {\
         roomtoggle.classList.toggle('on');\
         const isOn = roomtoggle.classList.contains('on');\
         asyncRoomStateSwitch(roomId, isOn);\
        });\
        toglContainer.appendChild(roomtoggle);\
        roomContainer.appendChild(toglContainer);\
        devices.forEach(device => {\
            const deviceContainer = document.createElement('div');\
            deviceContainer.className = 'container';\
            deviceContainer.id = `container${device.id}`;\
                \
            generateCommonDevInterface(deviceContainer, device.id, device.name, device.status);\
            if(!renderGeneratedDeviceWidget(deviceContainer, device)){\
                const header = document.createElement('div');\
                header.className = 'header';\
                header.textContent = 'UnknownDeviceType';\
                deviceContainer.appendChild(header);\
            }\
            if(device.status == 'on'){\
                anyOn = true;\
            }\
            roomContainer.appendChild(deviceContainer);\
        });\
\
        if(anyOn){\
            roomtoggle.classList.add('on');\
        }\
        rooms.appendChild(roomContainer);\
    }\
    roomsContainer.replaceChildren(rooms);\
    if (roomsContainer.hcsMasonryLayout) roomsContainer.hcsMasonryLayout();\
    for (var i = 0, l = listOfTempWidgets.length; i < l; ++i) {\
        createGauge(listOfTempWidgets[i].toString());\
        setTemperature(listOfTempWidgets[i].toString(), listOfTempValues[i]);\
        createHumidGauge(listOfHumidWidgets[i].toString());\
        setHumidity(listOfHumidWidgets[i].toString(), listOfHumidValues[i]);\
    }\
    listOfTempWidgets = [];\
    listOfHumidWidgets = [];\
    listOfHumidValues = [];\
    listOfTempValues = [];\
    window.scrollTo(scrollX, scrollY);\
}\
</script>";

#endif