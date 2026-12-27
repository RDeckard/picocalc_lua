# MeshCore Radio Client for PicoCalc<!-- omit in toc -->

The MeshCore client connects your PicoCalc to a MeshCore companion radio node over TCP, enabling messaging over LoRa mesh networks. It supports direct messages, channel messages, contact browsing, login authentication, battery monitoring, emoji shortcodes, and session logging.

- [Getting Started](#getting-started)
  - [Prerequisites](#prerequisites)
  - [Launching the Client](#launching-the-client)
- [Basic Usage](#basic-usage)
  - [Connecting to a Node](#connecting-to-a-node)
  - [Browsing Contacts](#browsing-contacts)
  - [Sending Direct Messages](#sending-direct-messages)
  - [Sending Channel Messages](#sending-channel-messages)
  - [Emoji Shortcodes](#emoji-shortcodes)
  - [Authentication](#authentication)
- [Verbose output](#verbose-output)
- [Session Logging](#session-logging)
- [Screen Layout](#screen-layout)
- [Commands Reference](#commands-reference)
- [Keyboard Shortcuts](#keyboard-shortcuts)
- [Message Types](#message-types)
- [Protocol Overview](#protocol-overview)
- [Tips and Best Practices](#tips-and-best-practices)

---

## Getting Started

### Prerequisites

- A MeshCore-compatible radio node (e.g., T-Beam, Heltec, RAK) running the MeshCore companion firmware with TCP server enabled
- A Wi-Fi build with the [shell and applications](Getting%20Started.md#files-on-the-sd-card) on the SD card
- A [Wi-Fi connection](wifi.md#from-the-shell) to the same network as the radio

### Launching the Client

From the PicoCalc shell, supply your companion node’s IP address and TCP port. For example, for a node at `192.168.4.1` listening on port `5000`, run the following command.

```
mesh 192.168.4.1 5000
```

Use `mesh -v 192.168.4.1 5000` for verbose output. Without an address or port the client uses the defaults in [main.lua](../sd_files/lua/apps/mesh/main.lua).

The client will auto-connect on launch and display the node name once the handshake completes.

---

## Basic Usage

### Connecting to a Node

Use `/disconnect` before switching to a different node. After a drop, `/connect` reuses the current settings.

```
/disconnect
/connect 192.168.4.1 5000
```

### Browsing Contacts

The node maintains a list of contacts (other radios it has heard). To browse them:

```
/contacts
```

This opens the contact list overlay:

- **Up/Down arrows** - navigate the list
- **Page Up/Page Down** - scroll quickly
- **Enter** - select a contact as your DM target
- **Esc** - return to the chat view

Contacts show a type indicator: `[C]` for companion/chat nodes, `[R]` for repeater nodes.

### Sending Direct Messages

Choose a recipient in `/contacts` or type `/target Steve` or `/target 3`. The first partial name match wins. Check the **To** line before typing a message.

Use `/msg Steve hello!` or `/msg 3 hello!` for a single message without changing your default recipient.

### Sending Channel Messages

Use `/ch 0 hello everyone!` to send to channel 0, even with a direct-message target selected. `/ch 2` sets the default channel for messages typed without a command. An active direct-message target still takes precedence.

After sending a channel message, you'll see `sent` confirmation. If repeaters forward the message, you'll see `heard 1 repeat`, `heard 2 repeats`, etc.

### Emoji Shortcodes

The PicoCalc terminal cannot display graphical emoji, so the client automatically converts them:

**Incoming messages**: UTF-8 emoji are converted to readable `:shortcode:` text. For example, a thumbs-up emoji appears as `:thumbsup:`.

**Outgoing messages**: You can type shortcodes and they will be converted to real emoji before sending. Recipients on mobile apps will see the graphical emoji.

```
hello :thumbsup:
great news :tada:
:fire: nice work
```

Common shortcodes:

| Shortcode | Emoji | Shortcode | Emoji |
|-----------|-------|-----------|-------|
| `:smile:` | smile | `:thumbsup:` | thumbs up |
| `:thumbsdown:` | thumbs down | `:heart:` | heart |
| `:fire:` | fire | `:100:` | 100 |
| `:tada:` | party | `:wave:` | wave |
| `:joy:` | tears of joy | `:thinking:` | thinking |
| `:rofl:` | rolling on floor | `:pray:` | folded hands |
| `:eyes:` | eyes | `:skull:` | skull |
| `:rocket:` | rocket | `:check:` | check mark |
| `:sunglasses:` | sunglasses | `:wink:` | wink |
| `:clap:` | clap | `:muscle:` | flexed bicep |

Unrecognized 4-byte emoji appear as `[?]`. The full list of supported shortcodes is in [emoji.lua](../sd_files/lua/apps/mesh/emoji.lua).

### Authentication

If your node requires a login, use `/login <password>`. The client shows the permission level when the login succeeds. Use `/logout` to sign out.

## Verbose output

Use `-v` before the address to show additional events such as path updates, radio packets and channel information on screen.

## Session Logging

Add a filename after the port to append messages and packet information to `/lua/var/log/` on the SD card.

```
mesh 192.168.4.1 5000 session.log
```

The log includes received packet details even without `-v`. Keep it private if the session contains personal messages.

## Screen Layout

```
+------------------------------------------------------+
| NodeName | connected | Batt: 3.85v                    |  <- Row 1: Status bar
| To: Steve | Mem: 180K                                 |  <- Row 2: Target/Channel
|                                                       |
| *** PicoCalc MeshCore Client                          |
| *** Connected to 192.168.4.1:5000                     |
| *** Node: MyNode                                      |
| *** 12 contacts loaded.                               |
| [Steve] hey, how's it going?                          |  <- Incoming DM
| [-> Steve] good, you?                                 |  <- Outgoing DM
| <Ch0> hello everyone                                  |  <- Channel message
|   > delivered                                         |  <- ACK confirmation
|   > heard 1 repeat                                    |  <- Repeater confirmation
|                                                       |
|------------------------------------------------------|  <- Separator
| > _                                                   |  <- Input line
+------------------------------------------------------+
```

- **Row 1** (blue): Node name, connection status, battery voltage
- **Row 2** (gray): Current DM target or channel, free memory, mode indicator
- **Message area**: Chat messages anchored to the bottom, scrollable
- **Input line**: Your typed input with cursor

---

## Commands Reference

| Command | Description |
|---------|-------------|
| `/connect [host] [port]` | Connect to a MeshCore node |
| `/disconnect` | Disconnect from the node |
| `/quit` | Exit the mesh client (also: press Esc) |
| `/contacts` | Open the contact list browser |
| `/target <name\|number>` | Set the default DM target |
| `/msg <name\|number> <text>` | Send a one-off DM to a contact |
| `/ch [index] [text]` | Send a channel message, or switch default channel |
| `/login <password>` | Authenticate with the node |
| `/logout` | Deauthenticate |
| `/battery` | Request battery status from the node |
| `/sync` | Manually fetch any pending messages |
| `/clear` | Clear the message buffer |
| `/tz [hours]` | Show or set the UTC offset |
| `/buffer [on\|off]` | Control the display buffer for screenshots |
| `/export <filename>` | Write contacts to CSV under `/lua/var/`. Choose an unused name. |
| `/help [command]` | Show available commands or help for a specific command |

---

## Keyboard Shortcuts

### Chat Mode

| Key | Action |
|-----|--------|
| **Enter** | Send message / execute command |
| **Esc** | Exit the client |
| **Up / Down** | Navigate input history |
| **Shift+Up / Shift+Down** | Scroll message area |
| **Page Up / Page Down** | Scroll message area (10 lines) |
| **Left / Right** | Move cursor in input |
| **Home / End** | Jump to start / end of input |
| **Backspace / Delete** | Delete character |

### Contact List Mode

| Key | Action |
|-----|--------|
| **Up / Down** | Navigate contact list |
| **Page Up / Page Down** | Scroll contact list quickly |
| **Home / End** | Jump to first / last contact |
| **Enter** | Select contact as DM target |
| **Esc** | Return to chat view |

---

## Message Types

Messages are color-coded in the chat view:

| Type | Color | Prefix | Description |
|------|-------|--------|-------------|
| Incoming DM | Light Blue | `[sender]` | Direct message received |
| Outgoing DM | White | `[-> contact]` | Direct message you sent |
| Channel In | Lime | `<Ch0>` | Channel message received |
| Channel Out | Green | `<Ch0>` | Channel message you sent |
| System | Cyan | `***` | Status and info messages |
| Error | Red | `!!!` | Error messages |
| ACK | Yellow | `  >` | Delivery confirmations and repeat counts |

---

## Protocol Overview

The client communicates with the MeshCore node using a binary TCP protocol:

- **Outbound frames**: `0x3C` + 2-byte little-endian size + payload (max 300 bytes)
- **Inbound frames**: `0x3E` + 2-byte little-endian size + payload (max 300 bytes)

On connect, the client sends an `APP_START` command identifying itself as a MeshCore CLI client. The node responds with `SELF_INFO` containing the node name, public key, radio configuration, and location.

The client then requests the device time (for message timestamps), the contact list, and battery status. After contacts load, it begins syncing any pending messages. Incoming messages are automatically fetched when the node signals `MESSAGES_WAITING`.

Battery voltage is polled automatically every ~30 seconds and displayed in the status bar.

The client syncs its clock from the node's device time response, with a fallback to the most recent contact `lastmod` timestamp. This is necessary because the PicoCalc has no RTC clock.

---

## Tips and Best Practices

The status bar shows the radio node’s battery voltage and the PicoCalc’s free memory. Use `/clear` to release the message buffer. The client keeps up to 40 messages and 200 contacts and stops adding contacts when less than 16 KiB remains free. Verbose output or a log file uses about 8 KiB more.

A direct message shows `sent (waiting for ack)` until the recipient’s node acknowledges it. `delivered` confirms that the acknowledgement arrived.
