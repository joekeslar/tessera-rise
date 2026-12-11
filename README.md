# Rise

Alarms on your Tessera screen. A tile shows the next alarm. Each alarm can start up to three things in Home Assistant
(automations, scripts or helpers): one **before** it rings, one **when it rings** and one **when you stop it**. When
it goes off it shows a popup over the screen and gives you **Snooze** and **Stop**.

The alarms are kept on the screen itself and ring on the screen's own clock, in Home Assistant's time zone. They
survive a restart of the screen or of Home Assistant, and so does an alarm that is ringing, snoozed or in its Before
minutes.

## Set up

1. In Home Assistant, make what an alarm should do. This can be an automation or a script that brightens the bedroom
   lights slowly, plays music on a speaker or opens the blinds, or a toggle helper (`input_boolean`) that your own
   automations watch.
2. Add the plugin to a screen in Tessera. The screen builds once.
3. In **Layout**, place the **Rise** tile from the library's **Plugins** group.
4. In the tile's inspector, choose up to six **Alarm actions**: the automations, scripts or helpers from step 1.
   Optionally choose a **Snooze helper** (a toggle helper), and how the **Clock** writes the time.
5. On the screen, tap the tile, then **+ New alarm**. Set the time, the days it repeats, the snooze minutes and the
   actions, then tap **Save**.

## Using it

- **The tile** shows the next alarm: the day, the time and how it repeats. Tap it to open your alarms.
- **The alarms card** lists every alarm (up to six). Tap the switch on a row to turn an alarm on or off, tap the row
  to change it, or tap **+ New alarm**.
- **Changing an alarm**: tap above a digit to count it up and below it to count it down (hours, tens of minutes,
  minutes). On 12 hours, tap **AM/PM**. Tap the days it repeats: none means once, all seven means every day. Set the
  snooze from 1 to 60 minutes (9 to start with). **Actions** opens the alarm's three actions (below); a new alarm
  starts with the first one at its ring. **Delete** removes it.
- **Actions**: step through the choices with the arrows for each of
  - **Before**: starts before the alarm rings, and **Start early** sets how long before: 5 to 90 minutes, in steps of
    5. For a light that brightens slowly, blinds that open, the heating.
  - **At ring**: starts when the alarm rings. Music, an announcement.
  - **On stop**: starts when you stop the alarm. All the lights on, the coffee machine, the morning news.

  - **Sound** (on a screen with a speaker): the alarm's tone, **Beeps**, **Chime** or **Gentle**, or **None**. Each
    tap plays the tone you chose. A new alarm starts with Beeps. See "Sound on the screen's speaker" below.

  Any of them can be **None**. Tap **Done** to go back to the alarm.
- **When it rings** the popup shows the time now in large digits, the alarm's name and time above them ("Wake up ·
  5:00 AM"), and **Snooze** and **Stop**; the tile shows the same two keys. **A touch anywhere else snoozes**: on the
  digits or the title, on the popup's close key, or beside the popup. Only the **Stop** key stops the alarm, so a
  sleepy hand that finds the screen can only snooze it. When the screen goes to standby the popup goes with it (that
  is not a snooze); the first touch wakes the screen and shows the popup again, and the next touch snoozes. With the
  **Alarm popup** switch off there is no popup, and a touch works the page as usual. An alarm that nobody stops stops
  by itself after an hour.
- **Before the alarm**: with an alarm at 6:30 and a Before action 20 minutes early, the Before action starts at 6:10
  without a popup; the tile says **Waking up** with the alarm's time and a **Stop** key, and the top bar shows the
  alarm's time. At 6:30 it rings as usual and starts its At ring action; the Before action keeps running. Stop before
  6:30 ends the Before action, cancels that morning's alarm and starts the On stop action; turning the alarm off in
  the list cancels it too. The list shows "20 min early" under such an alarm. An alarm you set or turn on at 6:20
  starts its Before action at once (with at least a minute to go); so does one whose screen had no clock at 6:10.
- **If the screen restarts** while an alarm is in its Before minutes, ringing or snoozed, it carries on where it was
  as soon as its clock is set again: **Waking up** until it rings, the popup again, or the snooze until it ends (it
  rings at once if that time has passed). Actions that already started are not started again. An alarm that was
  due an hour or more before the screen came back ends quietly, without its On stop action.
- **The top bar** can show the next alarm (within a day), the alarm that rings, or when a snoozed alarm rings again:
  add **Next alarm** under **From plugins** when you edit a top bar.

## Sound on the screen's speaker

On a screen with a speaker (the ESP32-P4 screens, the SenseCAP Indicator), Rise adds the **Alarm sound** part, on to
start with. Each alarm then has a **Sound** under its actions, and rings with its tone on the screen itself, with no
Home Assistant needed:

- The tone starts with the ring and repeats. The volume starts at 40 % and goes up by 10 % every 15 seconds to 90 %
  (never quieter than the screen's own volume). When the alarm stops or is snoozed, the screen's volume comes back.
  After a snooze it starts quiet again.
- It goes quiet after 15 minutes of ringing; the alarm itself rings on (popup, tile) until you stop it or the hour
  runs out.
- An alarm with **None** as its sound still rings out loud when its At ring action can't reach Home Assistant: after
  30 seconds it plays Beeps.
- A muted screen stays silent. The volume is not kept across a restart: an alarm that rings on after one starts quiet
  again.
- Screens without a speaker don't get the part and work exactly as before; an alarm keeps its sound if you edit it
  there.

The sound needs Tessera's firmware from 2026-12-11 (plugin API 0.29) or newer.

## What each action does, and when

| | Before | At ring | On stop |
|---|---|---|---|
| Its minutes before the alarm | Starts | | |
| The alarm rings | Keeps running | Starts | |
| Snooze | Keeps running | Stopped, and started again after the snooze | |
| Stop (on the screen, or the **Stop alarm** button) | Stopped, if it ran | Stopped | Starts |
| Stop before the alarm rings | Stopped | Never starts | Starts |
| Nobody stops it for an hour | Stopped | Stopped | Starts |

How an action is started and stopped depends on what it is:

| The action | Started | Stopped |
|---|---|---|---|
| An automation | Triggered (`automation.trigger`) | Its run is stopped (`automation.turn_off` with `stop_actions`), and it is turned on again two seconds later |
| A script | Started (`script.turn_on`) | Stopped (`script.turn_off`) |
| A toggle helper | Turned on | Turned off |

Stopping a run ends its steps; what it already did stays (a light stays as bright as it got). An alarm with no
actions only shows its popup.

Home Assistant has no "pause" for an automation or a script, so Snooze stops the run and starts it again when the
snooze is over.

**Snooze helper.** If you choose one, it is turned on while an alarm is snoozed and off when the alarm rings again or
is stopped. Use it in your automations ("while snoozed, dim the lights").

**Stopping the sound.** Stopping an automation or a script ends its steps, but a speaker that is already playing keeps
playing, on Snooze as well as on Stop. To silence it, have an automation react to the screen's **Alarm status** sensor
(below) and call `media_player.media_stop`, or let the script loop a short sound instead of playing one long one.

**Music on the screen's own speaker.** A screen with a speaker is a media player in Home Assistant too, so the alarm
can play on the screen itself. Make the At ring action a script that plays on it, and one automation that stops it
when the alarm is snoozed or stopped (use your screen's entity ids):

```yaml
# Script: the alarm's At ring action
sequence:
  - action: media_player.play_media
    target: { entity_id: media_player.bedroom_screen }
    data: { media_content_id: "https://example.com/morning-radio.mp3", media_content_type: music }
```

```yaml
# Automation: quiet while snoozed and after Stop
triggers:
  - trigger: state
    entity_id: sensor.bedroom_screen_alarm_status
    to: [snoozed, idle]
actions:
  - action: media_player.media_stop
    target: { entity_id: media_player.bedroom_screen }
```

After a snooze the script starts again, so the music starts again too.

**Snooze and the At ring action.** Snooze stops the At ring action and starts it again when the snooze is over (the
Before action keeps running). What happens is up to your automation:

- **Start over:** an automation that sets the light dim and brightens it from there does this on its own.
- **Carry on:** stopping the automation leaves the light where it got to (the plugin stops the automation, not the
  light). Brighten from the light's current level instead of from a fixed start, and the run after the snooze carries
  on from there:

  ```yaml
  repeat:
    until: "{{ state_attr('light.bedroom', 'brightness') | int(0) >= 255 }}"
    sequence:
      - action: light.turn_on
        target: { entity_id: light.bedroom }
        data: { brightness_step_pct: 5, transition: 55 }
      - delay: 60
  ```

- **Know it was snoozed:** the screen's **Alarm snoozes** sensor (below) is 0 when the alarm first rings and counts
  each snooze, so the At ring action can do something else after a snooze: carry on with the music instead of
  starting it over, or play louder each time (`{{ states('sensor.bedroom_screen_alarm_snoozes') | int > 0 }}`).

## In Home Assistant

The screen adds these entities to its device:

- **Alarm status** (sensor): `idle`, `waking` (the Before action runs), `ringing` or `snoozed`. Use it in
  automations, or instead of the three actions: one automation that triggers on `waking`, `ringing` and `idle` does
  the same. It changes at least half a second before an action starts, so an action that reads it when it starts sees the new
  value.
- **Alarm snoozes** (sensor): how many times the alarm was snoozed: 0 when it goes off, 1 after the first snooze, and
  so on. It keeps the count after Stop, so the On stop action can read it, until the next alarm. Like the status, it
  changes before an action starts.
- **Stop alarm** and **Snooze alarm** (buttons): stop or snooze from your phone, a voice assistant or an automation.
- **Alarm popup** (switch): whether an alarm shows its popup and lights the screen. On to start with.
- **Alarm 1** to **Alarm 6** (text, disabled to start with): how the screen keeps each alarm, one line each:
  `on|HHMM|days|snooze|at ring|name|helper|minutes|before|on stop`, with each action written short (`a:` an
  automation, `s:` a script, `h:` a helper). Change alarms on the screen, not here.

## Good to know

- Each screen keeps its own alarms. An alarm rings on the screen it was set on.
- An alarm rings while the screen has power and its clock is set, even when Home Assistant is away. Its action needs
  Home Assistant, and the screen must be allowed to perform Home Assistant actions (the ESPHome integration's option).
- An alarm that rings once turns itself off afterwards; turn it on again from the list.
- The actions an alarm can pick come from the tile's inspector. An alarm keeps its actions when you take a choice out
  of the inspector, until you pick another one. The names shown come from the inspector too.
- Alarms saved by version 0.1 keep their action as their At ring action.
- If another alarm rings while one is still running, the first one ends (its On stop action starts) and the new one
  takes over.
- Tried on: a real Waveshare 7-inch (ESP32-S3-Touch-LCD-7B), and the bench pictures of the CYD, the Guition 4-inch
  square, the Waveshare 4.3-inch portrait and the 10-inch JC8012P4A1. The sound is not yet tried on a screen with a
  speaker (the bench has none).
