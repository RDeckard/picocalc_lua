# Wi-Fi on PicoCalc Lua

Use a Wi-Fi build such as the Pico 2 W. At the `lua>` prompt, `sys.hasWifi` must be `true`. The Pico 1 build has no Wi-Fi module.

## From the shell

With the [optional shell](Getting%20Started.md#files-on-the-sd-card), run `wifi on` to connect. The startup script can reuse settings from `/lua/conf/wifi.conf`. Use `wifi status` to check your address, `wifi scan` to list nearby networks and `wifi off` to disconnect.

Type `exit` to return to the Lua prompt. The examples below use the built-in [Wi-Fi API](API.md#wifi---wi-fi-networking).

## Complete example

Start with `edit()` and run the program with **F5**. Set the two-letter country code for your location before the first call to `wifi.init`. This example uses a WPA2 network. Replace the sample network name and password. Scripts and editor drafts can keep a copy of anything you type.

```lua
if not sys.hasWifi then
  print("Wi-Fi unavailable")
  return
end

local ready, reason = wifi.init("GB")
if not ready then
  print(reason or "Wi-Fi initialization failed")
  return
end

local ok, err = wifi.connect("MyNetwork", "password")
if not ok then
  print(err)
  return
end

local info = wifi.getInfo()
if info then
  print("IP", info.ip)
  print("Gateway", info.gateway)
  print("Netmask", info.netmask)
end
print("Press a key to disconnect")
keys.wait(true)
wifi.disconnect()
```

For an open network, use `wifi.connect("OpenNetwork", "", wifi.AUTH_OPEN)`. The fourth argument is the connection timeout in milliseconds, initially 30000.

## Scanning for networks

After initialization, `wifi.scan()` waits for the scan to finish. It returns an array of networks or `nil` and an error. Each entry includes the network name, channel, signal strength in dBm and whether it requires authentication.

```lua
local networks, err = wifi.scan()
if not networks then
  print(err)
  return
end
for _, net in ipairs(networks) do
  local access = net.secure and "Secured" or "Open"
  print(net.ssid, net.channel, net.rssi, access)
end
```

## Troubleshooting

- If initialization fails for lack of memory, restart and initialize Wi-Fi before loading other programs. The network needs a contiguous block of about 64 KiB.
- `wifi.isInitialized()` checks the driver. `wifi.isConnected()` tells you whether the device has an IP address. See [status codes](API.md#status-codes) for details.
- Use `wifi.disconnect()` to leave the network. The driver keeps its memory until restart. Calling `wifi.deinit()` raises an error on this firmware.
