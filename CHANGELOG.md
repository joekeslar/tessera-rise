# Changelog

## 0.6.0
- On a screen with a speaker, an alarm can ring with a tone of its own (**Beeps**, **Chime** or **Gentle**): choose
  it under the alarm's actions. It gets louder over a minute or so, goes quiet after 15 minutes and stops with Snooze
  and Stop, and it rings even when Home Assistant is away. An alarm with no tone plays Beeps when its At ring action
  can't reach Home Assistant. Screens without a speaker are unchanged.
- **Needs Tessera's firmware from 2026-12-11 (plugin API 0.29) or newer**: update the screen first.

## 0.5.0
- The plugin is now called **Rise** (id `rise`), as it wakes you at any hour and sits beside Tessera's clocks
  without being one. Alarms, settings and Home Assistant entities are unchanged.

## 0.4.0
- While an alarm rings, a touch anywhere on the popup except **Stop** snoozes it: the digits, the title, the popup's
  close key or beside the popup. Before, closing the popup let the alarm ring on and brought the popup back after a
  minute. Stop still needs its own key. Standby, an alert or an update closing the popup does not snooze.

## 0.3.0
- An alarm that is ringing, snoozed or in its Before minutes carries on after the screen restarts: the popup comes
  back, a snooze ends when it would have, and a Before phase rings at its time. Actions already started are not
  started again. An alarm due an hour or more before the screen came back ends quietly, without its On stop action.
- An alarm set or turned on inside its Before minutes starts its Before action at once (with at least a minute to go),
  instead of ringing without it.
- New sensor **Alarm snoozes**: 0 when the alarm goes off, then how many times it was snoozed, so an action can tell
  a fresh ring from one after a snooze. It changes before an action starts, like **Alarm status**.

## 0.2.0
- Three actions per alarm: one **before** it rings (5 to 90 minutes early, for a light that brightens slowly or
  blinds that open), one **when it rings** and one **when you stop it**. Each can be an automation, a script or a
  helper. Set them under **Actions** in the alarm's editor.
- While the Before action runs, the tile says "Waking up" with a Stop key, and **Alarm status** is `waking`.
- Stop ends the Before and At ring actions, then starts the On stop action; so does an alarm that rings for an hour.
- The tile offers up to six actions to choose from (was four).
- **Alarm status** changes before an action starts (each action starts half a second or more after it), so an automation
  that reads it sees the new value.
- Alarms saved by earlier versions keep working: their action is their At ring action.
- A picture on the Plugins page.

## 0.1.2
- The alarm popup's big digits show the time now, as a clock does, and change with every minute. The alarm's own
  time moves to the title, after its name: "Wake up · 5:00 AM".

## 0.1.1
- Fixed: an alarm left ringing could freeze the screen's touch until it was restarted. When the screen goes to
  standby, the alarm popup now waits for a touch instead of waking the screen again every few minutes.
- The alarm icon in the popup pulses for half a minute, then stands still.

## 0.1.0
- First version: up to six alarms kept on the screen, each with its time, the days it repeats, its snooze minutes and
  an automation, script or helper it starts.
- A tile with the next alarm, and Snooze and Stop while one rings; a card to add, change and delete alarms; a popup
  when an alarm goes off; the next alarm in the top bar.
- Alarm status, Stop alarm and Snooze alarm in Home Assistant.
