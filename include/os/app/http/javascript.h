#ifndef JAVASCRIPT_H
#define JAVASCRIPT_H
#include <Arduino.h>
#if __has_include("generated/GeneratedDeviceConfiguration.hpp")
#include "generated/GeneratedDeviceConfiguration.hpp"
#else
#include "devices/fallback/DeviceConfiguration.hpp"
#endif

/**
 * @file include/os/app/http/javascript.h
 * @brief Device-independent browser helpers used by the Home Control Station HTTP interface.
 *
 * Device configuration serialization is appended from GeneratedDeviceConfiguration.hpp and is not
 * maintained as handwritten per-device JavaScript in this file.
 */



const String legacyJavascript = "\
<script>\
let interfaceVisible = true;\
document.addEventListener('visibilitychange', () => {\
  if (document.hidden) {\
    interfaceVisible = false;\
  } else {\
    interfaceVisible = true;\
    currentData = {};\
    if (typeof fetchData === 'function') fetchData();\
}});\
function createAsyncRequestWithRenderRoomsResponse(url, container = null){\
    const xhr = new XMLHttpRequest();\
    xhr.timeout = 10000;\
    if(container) {\
        showLoading(container);\
    }\
    xhr.open(\"GET\", url, true);\
    console.log(url);\
    xhr.onreadystatechange = function() {\
        if (xhr.readyState === 4) { \
            if (xhr.status === 200) { \
                console.log(xhr.responseText);\
                const [newData] = JSON.parse(xhr.responseText);\
                if (JSON.stringify(newData) !== JSON.stringify(currentData)) {\
                    currentData = newData;\
                    renderRooms(currentData);\
                }\
            } else { \
                console.log('Error with AJAX request');\
            }\
        }\
        if(container) {\
            hideLoading(container);\
        }\
    };\
    xhr.send();\
}\
let isNotificationPollingActive = 1;\
    function applySettings() {\
        var isHTTPServer = 'yes';\
        var isRCServer = document.querySelector('select[name=\"isRCServer\"]').value;\
        var SSID = document.querySelector('input[name=\"SSID\"]').value;\
        var Password = document.querySelector('input[name=\"Password\"]').value;\
        var PanelPassword = document.querySelector('input[name=\"UserPassword\"]').value;\
\
        let finalJson = {\
        httpActive:isHTTPServer,\
        rcServerActive:isRCServer,\
        network:SSID,\
        netPwd:Password,\
        cfgPwd:PanelPassword\
        };\
\
        let jsonString = JSON.stringify(finalJson);\
        console.log(\"Wygenerowany Config:\", jsonString);\
        fetch('/newCfgApply&', {method: 'POST', body: jsonString}).finally(function() {\
            window.location.href = '/';\
        });\
    }\
    function hcsMasonry(container) {\
        if (!container || container.hcsMasonryInit || typeof ResizeObserver === 'undefined') return;\
        container.hcsMasonryInit = true;\
        container.classList.add('masonry');\
        var layout = function() {\
            var cs = getComputedStyle(container);\
            var isGrid = cs.display === 'grid';\
            var gap = parseFloat(cs.columnGap) || 0;\
            Array.prototype.forEach.call(container.children, function(child) {\
                child.style.gridRowEnd = isGrid ? 'span ' + Math.ceil(child.getBoundingClientRect().height + gap) : '';\
            });\
        };\
        container.hcsMasonryLayout = layout;\
        var resizeObserver = new ResizeObserver(layout);\
        var watch = function() {\
            Array.prototype.forEach.call(container.children, function(child) { resizeObserver.observe(child); });\
            layout();\
        };\
        resizeObserver.observe(container);\
        new MutationObserver(watch).observe(container, {childList: true});\
        watch();\
    }\
    document.addEventListener('DOMContentLoaded', function() {\
        hcsMasonry(document.getElementById('rooms'));\
        hcsMasonry(document.querySelector('.container.settings-wide > form'));\
    });\
    function changeCredentials() {\
        var payload = {\
            network: document.getElementById('newSSID').value,\
            netPwd: document.getElementById('newWifiPassword').value,\
            cfgPwd: document.getElementById('newPanelPassword').value\
        };\
        fetch('/credentialsApply&', {method: 'POST', body: JSON.stringify(payload)})\
        .then(function(r) { return r.json(); })\
        .then(function(res) {\
            if (!res.ok) {\
                showMessage(res.error || 'Change failed.', function() { hidePopup('popup-overlay', 'popup-content'); });\
                return;\
            }\
            if (res.mode === 'local') {\
                showMessage('Settings saved. Device is restarting.', function() { window.location.href = '/'; });\
                return;\
            }\
            hidePopup('popup-overlay', 'popup-content');\
            showPopup('credentials-popup-overlay', 'credentials-popup-content');\
            document.getElementById('credentials-continue').disabled = true;\
            document.getElementById('credentials-node-list').innerHTML = '';\
            pollCredentialsStatus();\
        })\
        .catch(function() {\
            showMessage('Request failed.', function() { hidePopup('popup-overlay', 'popup-content'); });\
        });\
    }\
    function pollCredentialsStatus() {\
        fetch('/credentialsStatus')\
        .then(function(r) { return r.json(); })\
        .then(function(s) {\
            var html = '';\
            s.nodes.forEach(function(n) {\
                var label = n.status === 'ok' ? 'UpdateOk' : (n.status === 'nok' ? 'UpdateNOK' : (n.status === 'progress' ? 'Updating...' : 'Waiting...'));\
                var color = n.status === 'ok' ? '#5fd38d' : (n.status === 'nok' ? '#ff8a8f' : 'inherit');\
                html += '<div style=\"color:' + color + '\">' + n.ip + ' : ' + label + (n.reason ? ' (' + n.reason + ')' : '') + '</div>';\
            });\
            document.getElementById('credentials-node-list').innerHTML = html;\
            var finished = s.state === 'finished';\
            document.getElementById('credentials-continue').disabled = !finished;\
            document.getElementById('credentials-popup-message').textContent = finished ?\
                'Nodes marked UpdateOk already use the new settings and cannot be reached by this Master until it is changed too.' :\
                'Updating other nodes, please wait...';\
            if (s.state === 'running') { setTimeout(pollCredentialsStatus, 1000); }\
        })\
        .catch(function() { setTimeout(pollCredentialsStatus, 2000); });\
    }\
    function continueCredentialsChange() {\
        document.getElementById('credentials-continue').disabled = true;\
        fetch('/credentialsCommit').finally(function() {\
            document.getElementById('credentials-popup-message').textContent = 'Master is restarting with the new settings.';\
            setTimeout(function() { window.location.href = '/'; }, 8000);\
        });\
    }\
    function abortCredentialsChange() {\
        fetch('/credentialsAbort').finally(function() {\
            hidePopup('credentials-popup-overlay', 'credentials-popup-content');\
        });\
    }\
    function onRangeTimChanged(value) {\
        value = parseInt(value);\
        window.location.assign(\"/?tim\"+value+\"&\");\
    }\
    function onRangeChanged(value, devId) {\
        value = parseInt(value);\
        var url = \"/chngdvbr\"+value+\"DEV\"+devId+\"&\";\
        const container = document.getElementById('container' + devId);\
        createAsyncRequestWithRenderRoomsResponse(url, container);\
    }\
    function onWarmColdTemperatureChanged(value, devId) {\
        var url = '/chngwctm' + parseInt(value) + 'DEV' + devId + '&';\
        const container = document.getElementById('container' + devId);\
        createAsyncRequestWithRenderRoomsResponse(url, container);\
    }\
    function toggleDeviceConfig(checkbox) {\
        if (!checkbox) return;\
        var container = checkbox.closest('.device-container');\
        if (!container) return;\
        var statusText = container.querySelector('.status-text');\
        if (!statusText) return;\
        if (checkbox.checked) {\
            container.classList.remove('disabled');\
            statusText.textContent = 'Enabled';\
            container.querySelectorAll('input[type=\"text\"]').forEach(input => input.disabled = false);\
        } else {\
            container.classList.add('disabled');\
            statusText.textContent = 'Disabled';\
            container.querySelectorAll('input[type=\"text\"]').forEach(input => input.disabled = true);\
        }\
    }\
    function showExtraFields(select, deviceId) {\
        const deviceContainer = document.getElementById(deviceId);\
        if (!select || !deviceContainer) return;\
        const extraFields = deviceContainer.querySelectorAll('.extra-fields');\
        extraFields.forEach(field => {\
            field.classList.remove('visible');\
        });\
        const selectedValue = select.value;\
        const fieldsToShow = deviceContainer.querySelector(`.extra-${selectedValue}`);\
        if (fieldsToShow) {\
            fieldsToShow.classList.add('visible');\
        }\
        updateConditionalFields(deviceContainer);\
    };\
    function updateConditionalFields(container) {\
        container.querySelectorAll('[data-show-field]').forEach(field => {\
            const control = document.getElementById(field.dataset.showField);\
            field.style.display = control && control.value !== field.dataset.showNot ? '' : 'none';\
        });\
    }\
    function roomMappingCreateString(count)\
    {\
        let roomMappings = [];\
        var mappingStr = '';\
        var lengthCount = 0;\
        for (let i = 1; i <= count; i++) {\
            var dataId = document.getElementById(\"roomMappingID\" + i).value;\
            var dataName = document.getElementById(\"roomMappingName\" + i).value;\
            \
            roomMappings.push({\
            roomId:dataId,\
            roomName:dataName\
            });\
        }\
        let finalJson = {\
            mappingsCount:count,\
            roomMapping:roomMappings\
        };\
        let jsonString = JSON.stringify(finalJson);\
        console.log(\"Wygenerowany room mapping JSON:\", jsonString);\
        url = '/roomMappingApply&' + jsonString;\
        window.location.href = url;\
    };\
    window.onload = function() {\
        document.querySelectorAll('.device-container').forEach(container => {\
            container.addEventListener('change', function() { updateConditionalFields(container); });\
            var checkbox = container.querySelector('input[type=\"checkbox\"]');\
            if (!checkbox || !container.querySelector('.status-text')) return;\
            toggleDeviceConfig(checkbox);\
            checkbox.addEventListener('change', function() {\
                toggleDeviceConfig(this);\
            });\
        });\
\
        for (let slot = 1; slot <= 6; slot++) {\
            showExtraFields(document.getElementById('type' + slot), 'device-' + slot);\
        }\
    };\
\
\
        function showMessage(message, action) {\
            const popupMessage = document.getElementById('popup-message');\
            const popupButton = document.getElementById('popup-button');\
\
            popupMessage.textContent = message;\
\
            if (typeof action === 'string') {\
                popupButton.onclick = function () {\
                    window.location.href = action;\
                };\
            } else if (typeof action === 'function') {\
                popupButton.onclick = function () {\
                    action();\
                };\
            }\
\
            showPopup('popup-overlay', 'popup-content');\
\
            document.getElementById('popup-overlay-close').onclick = function () {\
                hidePopup('popup-overlay', 'popup-content');\
            };\
        }\
        function showPopup(overlay, content) {\
            const popupOverlay = document.getElementById(overlay);\
            const popupContent = document.getElementById(content);\
\
            popupOverlay.classList.remove('hidden-popup');\
            popupOverlay.classList.add('visible-popup');\
            popupContent.classList.add('show');\
        }\
\
        function hidePopup(overlay, content) {\
            const popupOverlay = document.getElementById(overlay);\
            const popupContent = document.getElementById(content);\
\
            popupOverlay.classList.remove('visible-popup');\
            popupOverlay.classList.add('hidden-popup');\
            popupContent.classList.remove('show');\
            isNotificationPollingActive = 1;\
        };\
        function showPasswordPopup() {\
            const passwordPopupOverlay = document.getElementById('password-popup-overlay');\
            const passwordPopupContent = document.getElementById('password-popup-content');\
\
            passwordPopupOverlay.classList.remove('hidden-popup');\
            passwordPopupOverlay.classList.add('visible-popup');\
            passwordPopupContent.classList.add('show');\
\
            document.getElementById('password-popup-close').onclick = function () {\
                hidePopup('password-popup-overlay', 'password-popup-content');\
            };\
            setTimeout(function() {\
                document.getElementById(\"password-input\").focus();\
            }, 0);\
        }\
        let advancedControlsCleanup = [];\
        function closeAdvancedControls() {\
            advancedControlsCleanup.forEach(cleanup => { try { cleanup(); } catch (error) { console.error(error); } });\
            advancedControlsCleanup = [];\
            hidePopup('advanced-ctrl-overlay', 'advanced-ctrl-popup');\
        }\
        function showAdvancedControls() {\
            const popupOverlay = document.getElementById('advanced-ctrl-overlay');\
            const popupContent = document.getElementById('advanced-ctrl-popup');\
            const popupMessage = document.getElementById('advanced-ctrl-popup-msg');\
\
            document.getElementById('advanced-ctrl-popup-close').onclick = function () {\
                closeAdvancedControls();\
            };\
\
            popupOverlay.classList.remove('hidden-popup');\
            popupOverlay.classList.add('visible-popup');\
            popupContent.classList.add('show');\
            popupMessage.innerHTML = '';\
\
        }\
\
        function submitPassword() {\
            const passwordValue = document.getElementById('password-input').value;\
            alert(`Password entered: ${passwordValue}`);\
            hidePopup(document.getElementById('password-popup-overlay'), document.getElementById('password-popup-content'));\
        }\
        function submitPassword() {\
            const passwordValue = document.getElementById('password-input').value;\
            hidePopup('password-popup-overlay', 'password-popup-content');\
            fetch('/passwordApply', {method: 'POST', body: passwordValue}).finally(function() {\
                setTimeout(function() { window.location.href = '/config'; }, 1000);\
            });\
        }\
        function hexToRgb(hex) {\
            const match = hex.match(/^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i);\
            if (match) {\
                return {\
                    r: parseInt(match[1], 16),\
                    g: parseInt(match[2], 16),\
                    b: parseInt(match[3], 16)\
                };\
            }\
            return null;\
        }\
        function sendColor(stripId) {\
            const colorInput = document.getElementById(`colorInput${stripId}`);\
            const color = colorInput.value;\
            const rgbColor = hexToRgb(color);\
            if (rgbColor) {\
                const url = `/ledStripColor?id=${stripId}&r=${rgbColor.r}&g=${rgbColor.g}&b=${rgbColor.b}`;\
                window.location.href = url;\
            }\
        }\
        function openColorPicker(index) {\
            const backdrop = document.querySelector(\".popup-backdrop\");\
            selectedLedIndex = index;\
            colorInput.value = 0xFF00FA;\
            colorPickerPopup.style.display = \"flex\";\
            backdrop.style.display = \"block\";\
        }\
\
        function closePopup() {\
            const backdrop = document.querySelector(\".popup-backdrop\");\
            colorPickerPopup.style.display = \"none\";\
            backdrop.style.display = \"none\";\
        }\
        function rgbToHex(rgb) {\
            return rgb;\
        }\
        function colorClickedAction(index) {\
            const ledStrip = document.getElementById(\"ledStrip\");\
            const colorPickerPopup = document.getElementById(\"colorPickerPopup\");\
            const colorInput = document.getElementById(\"colorInput\");\
            const confirmButton = document.getElementById(\"confirmColorButton\");\
            const cancelButton = document.getElementById(\"cancelColorButton\");\
\
            openColorPicker(index);\
\
            confirmButton.addEventListener(\"click\", () => {\
            const rgbColor = hexToRgb(colorInput.value);\
            closePopup();\
\
            const url = `/ledColor?id=2&led=${selectedLedIndex}&r=${rgbColor.r}&g=${rgbColor.g}&b=${rgbColor.b}`;\
                window.location.href = url;\
            });\
            cancelButton.addEventListener(\"click\", closePopup);\
        }\
\
function getRoomChangeUrl(room, state) {\
    let json = {roomId: room, state: state};\
    let jsonString = JSON.stringify(json);\
    let url = '/stRmChng&' + jsonString;\
    return url;\
}\
function asyncRoomStateSwitch(room, state){\
    var url = getRoomChangeUrl(room, state);\
    createAsyncRequestWithRenderRoomsResponse(url);\
}\
function asyncLiveAnimation(device, val, seg){\
    let json = {devId: device, state: val};\
    if (seg !== undefined) { json.seg = seg; }\
    let jsonString = JSON.stringify(json);\
    const container = document.getElementById('container' + device);\
    let url = '/ledsLiveSwtch&' + jsonString;\
    createAsyncRequestWithRenderRoomsResponse(url, container);\
}\
function asyncDeviceStateSwitch(device, state){\
var url = '/stDvstte' + device.toString() + 'state';\
const container = document.getElementById('container' + device);\
if(state === 1){\
    url = url + '1&';\
}else {\
    url = url + '0&';\
}\
createAsyncRequestWithRenderRoomsResponse(url, container);\
}\
function asyncSegSwitch(device, segment, state){\
let json = {\"devId\":device, \"seg\":segment, \"state\":state};\
var url = '/segSwtch&' + JSON.stringify(json);\
const container = document.getElementById('container' + device);\
createAsyncRequestWithRenderRoomsResponse(url, container);\
}\
  function showLoading(container) {\
    container.classList.add(\"loading\");\
    const overlay = container.querySelector(\".loading-overlay\");\
    if (overlay) {\
        overlay.style.display = \"flex\";\
    }\
}\
\
function hideLoading(container) {\
    container.classList.remove(\"loading\");\
    const overlay = container.querySelector(\".loading-overlay\");\
    if (overlay) {\
        overlay.style.display = \"none\";\
    }\
}\
function displayNotifications(data){\
    if (data.count > 0) {\
        isNotificationPollingActive = 0;\
        const notificationsList = document.getElementById('notificationsList');\
\
        showPopup('notifications-popup-overlay', 'notificationsPopup');\
\
        notificationsList.innerHTML = \"\";\
\
        data[\"notifications:\"].forEach(notification => {\
            const notificationDiv = document.createElement('div');\
            notificationDiv.className = 'notification';\
            switch (notification.type){\
            case 0:\
                notificationDiv.classList.add('info');\
                break;\
            case 1:\
                notificationDiv.classList.add('warning');\
                break;\
            case 2:\
                notificationDiv.classList.add('error');\
                break;\
            default:\
            }\
\
            const titleDiv = document.createElement('div');\
            titleDiv.className = 'notification-title';\
            titleDiv.textContent = notification.title;\
\
            const timeDiv = document.createElement('div');\
            timeDiv.className = 'notification-body';\
            timeDiv.textContent = notification.time;\
\
            const bodyDiv = document.createElement('div');\
            bodyDiv.textContent = notification.body;\
\
            notificationDiv.appendChild(titleDiv);\
            notificationDiv.appendChild(timeDiv);\
            notificationDiv.appendChild(bodyDiv);\
\
            notificationsList.appendChild(notificationDiv);\
        });\
\
        document.getElementById('notification-popup-overlay-close').onclick = function () {\
            hidePopup('notifications-popup-overlay', 'notificationsPopup');\
        };\
    }\
}\
\
async function getNotifications() {\
    if (isNotificationPollingActive) {\
        try {\
                console.log(\"Trying to get notifications\");\
                const response = await fetch('/getNotifications');\
                const newData = await response.json();\
    \
                displayNotifications(newData);\
        } catch (error) {\
            console.error('Error fetching notifications data:', error);\
        }\ 
    };\
}\
function downloadDeviceConfiguration(){\
    const xhr = new XMLHttpRequest();\
    var urlreq = '/dwlddevcfg';\
    xhr.open(\"GET\", urlreq, true);\
    xhr.onreadystatechange = function() {\
        if (xhr.readyState === 4) { \
            if (xhr.status === 200) { \
                    const element = document.createElement('a'); \
                    element.setAttribute('href', 'data:text/plain;charset=utf-8,' + (xhr.responseText));\
                    element.setAttribute('download', 'HomeControlStationConfig.json');\
                    document.body.appendChild(element);\
                    element.click();\
                    document.body.removeChild(element);\
            } else { \
                console.log('Error with AJAX request');\
            }\
        }\
    };\
    xhr.send();\
}\
function uploadConfigFile() {\
  const input = document.createElement('input');\
  input.type = 'file';\
  input.accept = '.json';\
  input.addEventListener('change', function (event) {\
    const file = event.target.files[0];\
    if (file) {\
      const reader = new FileReader();\
      reader.onload = function (e) {\
      var url = '/loaddeicvcfg&' + e.target.result;\
      const xhr = new XMLHttpRequest();\
      xhr.open(\"GET\", url, true);\
      xhr.onreadystatechange = function() {\
        if (xhr.readyState === 4) { \
            if (xhr.status === 200) { \
                window.location.href = '/';\
            } else { \
                console.log('Error with AJAX request');\
            }\
        }\
      };\
      xhr.send();\
    };\
      reader.readAsText(file);\
    }\
  });\
  input.click();\
}\
function getExtendedControlsRequest(id, devContainer){\
    let json = {\"devId\":id};\
    let jsonString = JSON.stringify(json);\
    var url = '/getExtendedControls&' + jsonString;\
    showLoading(devContainer);\
    const xhr = new XMLHttpRequest();\
    xhr.open(\"POST\", url, true);\
    xhr.onreadystatechange = function() {\
        if (xhr.readyState === 4) { \
            if (xhr.status === 200) { \
                console.log('Advanced controls respose:' + xhr.responseText);\
                try {\
                    mountAdvancedControls(JSON.parse(xhr.responseText));\
                } catch (error) {\
                    console.error('Invalid advanced-controls response:', error);\
                }\
            } else { \
                console.log('Error with AJAX request');\
            }\
        }\
        hideLoading(devContainer);\
    };\
    xhr.send();\
}\
async function sendAdvancedControls(deviceId, payload, additionalParam = 255){\
    const bytes = Array.from(payload, value => Math.max(0, Math.min(255, Number(value) || 0)));\
    const request = JSON.stringify({devId:deviceId, additionalParam:additionalParam, payload:bytes});\
    try {\
        const response = await fetch('/setAdvancedControls&', {method:'POST', body:request});\
        if (!response.ok || (await response.json()).ok !== true) return false;\
        if (typeof fetchData === 'function') await fetchData();\
        return true;\
    } catch (error) {\
        console.error('Advanced-controls update failed:', error);\
        return false;\
    }\
}\
function mountAdvancedControls(response){\
    showAdvancedControls();\
    const root = document.getElementById('advanced-ctrl-popup-msg');\
    const header = document.getElementById('adv-ctrl-head');\
    if (response.error) { header.textContent = 'Advanced controls'; root.textContent = response.error; return; }\
    header.textContent = response.deviceName;\
    root.innerHTML = response.template;\
    const script = root.querySelector('script[type=\"application/x-hcs-advanced-controls\"]');\
    if (!script) { root.textContent = 'Advanced-controls template has no controller script.'; return; }\
    const context = {\
        root: root, deviceId: response.deviceId, deviceType: response.deviceType, deviceName: response.deviceName,\
        payload: Uint8Array.from(response.payload || []),\
        descriptionBytes: Uint8Array.from(response.descriptionBytes || []),\
        save: payload => sendAdvancedControls(response.deviceId, payload, 255),\
        action: additionalParam => sendAdvancedControls(response.deviceId, [], additionalParam),\
        close: closeAdvancedControls,\
        onCleanup: cleanup => advancedControlsCleanup.push(cleanup),\
        showError: message => { root.textContent = message; }\
    };\
    try { new Function('context', script.textContent)(context); }\
    catch (error) { console.error(error); root.textContent = 'Advanced-controls template failed to initialize.'; }\
}\
function updateCurLimVal(id, val) {\
    var value = Math.round((val/255)*100);\
    document.getElementById(id).value=value;\
    document.getElementById(id).realValue=val;\
}\
\
\
function updateLocalDateTime(initialDateTime, elementId = 'currentDateTime') {\
    const dateTimeElement = document.getElementById(elementId);\
    if (!dateTimeElement) {\
        console.error(`Element o ID \"${elementId}\" nie istnieje`);\
        return null;\
    }\
    \
    let currentDate;\
    try {\
        const dateParts = initialDateTime.split(' ')[0].split('.');\
        const timeParts = initialDateTime.split(' ')[1].split(':');\
        \
        const year = parseInt(dateParts[0], 10);\
        const month = parseInt(dateParts[1], 10) - 1;\
        const day = parseInt(dateParts[2], 10);\
        const hours = parseInt(timeParts[0], 10);\
        const minutes = parseInt(timeParts[1], 10);\
        const seconds = parseInt(timeParts[2], 10);\
        \
        currentDate = new Date(year, month, day, hours, minutes, seconds);\
        \
        if (isNaN(currentDate.getTime())) {\
            throw new Error('Nieprawidłowa data');\
        }\
    } catch (error) {\
        console.warn('Błąd parsowania daty:', error);\
        currentDate = new Date();\
    }\
    \
    function updateDateTime() {\
        currentDate.setSeconds(currentDate.getSeconds() + 1);\
        \
        const year = currentDate.getFullYear();\
        const month = (currentDate.getMonth() + 1).toString().padStart(2, '0');\
        const day = currentDate.getDate().toString().padStart(2, '0');\
        const hours = currentDate.getHours().toString().padStart(2, '0');\
        const minutes = currentDate.getMinutes().toString().padStart(2, '0');\
        const seconds = currentDate.getSeconds().toString().padStart(2, '0');\
        \
        const formattedDateTime = `${year}.${month}.${day} ${hours}:${minutes}:${seconds}`;\
        dateTimeElement.textContent = formattedDateTime;\
    }\
    \
    updateDateTime();\
    return setInterval(updateDateTime, 1000);\
}\
(function() {\
  const syncRange = range => {\
    const min = parseFloat(range.min) || 0;\
    const max = range.max === '' ? 100 : parseFloat(range.max);\
    const fill = max > min ? (parseFloat(range.value) - min) * 100 / (max - min) : 0;\
    range.style.setProperty('--fill', fill + '%');\
  };\
  const syncAllRanges = () => document.querySelectorAll('input[type=range]').forEach(syncRange);\
  document.addEventListener('input', event => {\
    if (event.target && event.target.type === 'range') syncRange(event.target);\
  }, true);\
  document.addEventListener('DOMContentLoaded', () => {\
    syncAllRanges();\
    new MutationObserver(syncAllRanges).observe(document.body, { childList: true, subtree: true });\
  });\
})();\
</script>";

const String javascript = legacyJavascript + generatedDeviceConfigurationJs;

#endif


        

        