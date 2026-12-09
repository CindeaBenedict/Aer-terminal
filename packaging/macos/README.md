# aer for macOS (Apple Silicon)

A small, fast native terminal. Needs a Mac with an Apple chip (M1 or later) and macOS 11 or newer.

## Install
1. Open the `.dmg` and drag **aer** onto **Applications**.
2. Open aer from Applications.

## "Apple could not verify aer…"
This test build is not yet signed with an Apple Developer ID, so macOS blocks it the first time:
1. Click **Done** (not "Move to Bin").
2. Open **System Settings → Privacy & Security**, scroll down, and click **Open Anyway** next to
   the message about aer. Confirm with your password or Touch ID.
3. aer now opens normally from then on.

Alternative for Terminal users: `xattr -dr com.apple.quarantine /Applications/aer.app`

## Settings
`⌘,` opens the settings tab. Settings are saved in `~/.config/aer/aer.conf`.

## Found a problem?
Please report it on the project's GitHub issues page (the "Report a problem" link on the download
page), with your macOS version, your Mac model and what you did before it happened.
