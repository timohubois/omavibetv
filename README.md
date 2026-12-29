# OmaVibeTV

Turn a VibeTV into a Wi-Fi desk display for Omarchy. Show the clock, agent usage, system stats or weather. Control it from the bar or a browser. The clock keeps running when your computer is off.

<p>
  <img src="images/remote.png" width="310" align="top" alt="OmaVibeTV remote with clock, agent usage and brightness controls">
  <img src="images/settings.png" width="310" align="top" alt="Omarchy theme, sharing and connection settings">
</p>

## Install

On x86-64 Omarchy:

```sh
omarchy plugin install https://github.com/timohubois/omavibetv --enable
```

The Linux helper and firmware are included. The plugin uses standard Omarchy tools (Quickshell, Git, `jq`, `flock` and `systemd-inhibit`). No compilation or extra downloads are needed. Installing the plugin doesn’t flash the TV.

You’ll need a 4 MiB ESP8266 SmallTV with a 240 × 240 ST7789 display, a USB data cable and a trusted 2.4 GHz WPA2 network. Local HTTP traffic is unencrypted.

**Permissions:** USB setup uses NetworkManager to read the current Wi-Fi password only when you confirm the transfer. If you lack serial access, you can authorize the selected USB adapter through a system prompt (`pkexec` and `setfacl`). This grants access to that device, not permanent group membership.

**Flashing replaces VibeTV and erases its settings and pairings.**

1. Connect the TV over USB. Open the bar widget → **Maintenance → Verify display**.
2. Select **Prepare recovery**, then **Test recovery in memory**. Stop if either check fails.
3. Choose **Review installation** and confirm the display. Keep USB connected through both checks and the reboot.
4. Choose **Set up Wi-Fi** to transfer your network settings and pair the desktop.
5. Enable only the feeds you want under **Settings → Sharing**. All start off.

Keep a private copy of `~/.local/state/omavibetv/recovery/`. You need both the ZIP and its receipt to restore your TV.

## Controls

Click the widget to open the remote. Scroll to switch workspaces, middle-click to toggle rotation or right-click to turn the screen on or off.

**Settings → Wi-Fi** shows the connected network. Switching Wi-Fi off disconnects both remotes until you restart the TV or turn it back on over USB. **Forget network** removes the network, password and pairings but keeps display preferences.

For a phone, choose **Settings → Web remote → Pair browser**. Open [omavibetv.local](http://omavibetv.local/) on the same Wi-Fi and enter the code on the TV. For temporary access, choose **Continue with Omarchy** and approve the matching number on your desktop.

<details>
<summary>Sharing and privacy</summary>

Agents shows each subscription’s limits, plan and prepaid balance, plus token totals for today and the past week. Multiple accounts at one provider are numbered; `*` marks the active account. Prompts, account names, local model status and spending amounts stay on your computer.

Agents and System readings expire after 90 seconds without updates. Weather expires after three hours. Choose a city in Omarchy Weather to skip IP-based location lookup. Forecasts: [Open-Meteo](https://open-meteo.com/) ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), [non-commercial API](https://open-meteo.com/en/terms)). Temperatures are rounded and weather codes shown as icons.

Following the desktop lock blanks the TV and pauses sharing while connected. It can’t protect the screen if the connection drops.

</details>

<details>
<summary>Updates, disable and removal</summary>

**Plugin:** Git installations check the installation’s Git remote about every 12 hours. Notices appear only in the panel. Open **Updates** to check manually or install through Omarchy, or run `omarchy plugin update omavibetv` after maintenance finishes. Neither flashes the TV. If Omarchy 4.6.3 keeps the old controls, run `omarchy restart shell` on an unlocked desktop.

**TV:** The panel compares the connected TV with the bundled firmware. For a Wi-Fi update, use the computer with the recovery backup. Choose **Show update code on TV**, enter the one-time code only in Omarchy and confirm. The code authenticates the firmware transfer and never goes over Wi-Fi. The TV shows progress while it prepares and checks the update. Keep power connected through the reboot, even when the bar reaches 100%. USB installation progress appears in Omarchy only. Settings are preserved, but a power cut during installation can require a USB factory reset. Older builds without Wi-Fi updates need one USB update in **Maintenance**.

`omarchy plugin disable omavibetv` stops desktop sync. `omarchy plugin remove omavibetv` also removes the plugin. Both keep your recovery files. To revoke access, unpair the desktop first.

</details>

<details>
<summary>Restore VibeTV</summary>

Connect USB to the computer that installed OmaVibeTV. In **Maintenance**, verify the display, test recovery in memory and confirm the factory reset. Leave USB connected until reboot. This restores the original application with default assets, not personal settings.

If interrupted, reopen **Maintenance** on the same computer. Never delete a pending receipt or use another display’s backup.

</details>

<details>
<summary>Verify the bundled binaries</summary>

To reproduce a build, check out the commit you want to verify. Follow its [build workflow](.github/workflows/checks.yml) in a disposable x86-64 container using the pinned Arch image, package snapshot and `esp-serial-flasher` revision. Build the firmware first to generate the helper’s preview assets, then build and stage the helper with CMake.

```sh
cmp plugin/omavibetv-helper build/install/omavibetv-helper
diff -r plugin build/stage/plugin
```

Both commands should exit successfully without output. CI also prints the SHA-256 digests of the bundled and rebuilt helpers.

</details>

Independent of Omarchy and VibeTV. [MIT](LICENSE) · Firmware for ESP8266 only.
