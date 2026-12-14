#pragma once

#include <pgmspace.h>

const char kControlPage[] PROGMEM = R"CASTFORM(<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>Castform Control</title>
  <style>
    :root { font: 16px system-ui, sans-serif; color: #17283a; background: #eaf0f5; }
    body { margin: 0; }
    main { width: min(42rem, calc(100% - 2rem)); margin: 2rem auto; }
    h1 { font-size: clamp(1.8rem, 8vw, 2.5rem); margin: 0; }
    h2 { font-size: 1.13rem; margin: 0 0 .8rem; }
    p { margin: .5rem 0; }
    section {
      margin: .9rem 0; padding: 1rem; border: 1px solid #cbd9e4;
      border-radius: .85rem; background: white;
    }
    button, input { font: inherit; }
    button {
      min-height: 2.7rem; padding: .5rem .7rem; color: inherit;
      border: 1px solid #aec1d0; border-radius: .45rem; background: #edf4f8;
      cursor: pointer;
    }
    button[data-command="sunny"] { background: #ffefc9; border-color: #d7b165; }
    button[data-command="snow"] { background: #edfbff; border-color: #abcedd; }
    button[data-command="rainy"] { background: #e3f1fa; border-color: #8db8d6; }
    button:disabled { opacity: .6; cursor: default; }
    :focus-visible { outline: 3px solid #17608a; outline-offset: 2px; }
    .actions { display: flex; gap: .5rem; flex-wrap: wrap; }
    .readout { font-weight: 650; }
    .details { color: #42586b; }
    label { display: inline-block; margin: .55rem .55rem .55rem 0; }
    input[type="number"] { display: block; width: 7ch; padding: .35rem; margin-top: .2rem; }
    input[type="range"] { width: 100%; margin: .5rem 0; accent-color: #205b83; }
    output { font-variant-numeric: tabular-nums; }
    #message { min-height: 1.4rem; color: #42586b; }
    #message[data-error="true"] { color: #9f2824; }
    [hidden] { display: none !important; }
  </style>
</head>
<body>
<main>
  <h1>Castform Control</h1>
  <p id="message" role="status">Connecting…</p>
  <section aria-label="Machine status">
    <p class="readout" id="state">Waiting for board status</p>
    <p class="details" id="hardware"></p>
    <p class="details" id="movement"></p>
    <p class="details" id="boot-info"></p>
  </section>

  <section id="servo" hidden>
    <h2>Servo calibration</h2>
    <div class="actions">
      <button data-command="sunny">Sunny</button>
      <button data-command="rainy">Rainy</button>
      <button data-command="snow">Snow</button>
      <button data-command="center">Center servo</button>
      <button data-command="stop">Stop &amp; release</button>
    </div>
    <label><input id="gradual" type="checkbox" checked> Gradual movement</label>
    <div>
      <label for="pulse">Preview pulse</label>
      <output id="selected" for="pulse">1500 µs</output>
      <input id="pulse" type="range" min="500" max="2500" step="10" value="1500">
    </div>
    <button data-command="pulse">Send preview</button>
    <form id="endpoints">
      <label>Sunny endpoint (µs)
        <input id="sunny-pulse" type="number" min="500" max="2500" step="10" required>
      </label>
      <label>Rainy endpoint (µs)
        <input id="rainy-pulse" type="number" min="500" max="2500" step="10" required>
      </label>
      <button type="submit">Save endpoints</button>
    </form>
  </section>

  <section id="weather" hidden>
    <h2>Weather</h2>
    <p class="readout" id="weather-state"></p>
    <div class="actions">
      <button data-command="auto" id="auto" hidden>Use automatic weather</button>
      <button data-command="refresh">Fetch weather</button>
      <button data-command="offline">Test offline</button>
      <button data-command="online">Resume fetching</button>
    </div>
  </section>

  <section id="load" hidden>
    <h2>Full-load test</h2>
    <p id="load-state">12 transitions, at least 3 seconds apart.</p>
    <div class="actions">
      <button data-command="load">Run test</button>
      <button data-command="stop">Stop test</button>
    </div>
  </section>

  <section id="sneeze" hidden>
    <h2>Sneeze helper</h2>
    <p class="readout" id="sneeze-state"></p>
    <p class="details" id="sneeze-replies"></p>
    <p class="details" id="sneeze-note" hidden></p>
    <div class="actions">
      <button data-sneeze="sneeze-off" id="sneeze-toggle">Pause until restart</button>
      <button data-sneeze="bless" id="bless">Play "Bless you!"</button>
    </div>
  </section>
</main>
<script>
  const byId = (id) => document.getElementById(id);
  const message = byId("message");
  const pulse = byId("pulse");
  let pending = false;
  const queuedCommands = [];
  let commandError = false;
  let savedInputsLoaded = false;
  let holdMessageUntil = 0;
  const sneezeReasons = {
    mic: "The microphone did not start. Check the J9 cable, then restart.",
    selftest: "Self-test failed. Rebuild and upload the firmware.",
    memory: "Not enough memory. Report this; the rest of Castform still works."
  };
  const commandDone = {
    bless: 'Playing "Bless you!"',
    "sneeze-off": "Sneeze helper paused until restart.",
    "sneeze-on": "Sneeze helper listening."
  };

  function showMessage(text, error = false) {
    message.dataset.error = String(error);
    message.textContent = text;
  }

  function since(seconds) {
    if (seconds < 60) return seconds + " sec ago";
    if (seconds < 7200) return Math.round(seconds / 60) + " min ago";
    return Math.round(seconds / 3600) + " h ago";
  }

  function showSneeze(state) {
    const sneeze = state.sneeze;
    byId("sneeze").hidden = !sneeze;
    if (!sneeze) return;
    const toggle = byId("sneeze-toggle");
    byId("sneeze-state").textContent = !sneeze.ready
      ? sneezeReasons[sneeze.reason] || "Sneeze helper unavailable."
      : !sneeze.enabled ? "Paused until restart."
      : sneeze.practiceModel ? "Practice model installed: replies are off until a trained model is uploaded."
      : "Listening for sneezes.";
    toggle.dataset.sneeze = sneeze.enabled ? "sneeze-off" : "sneeze-on";
    toggle.textContent = sneeze.enabled ? "Pause until restart" : "Resume listening";
    toggle.disabled = !sneeze.ready;
    byId("bless").disabled = !state.speakerReady;
    const replies = sneeze.replies;
    byId("sneeze-replies").textContent = replies === 0 ? "No replies yet."
      : replies + (replies === 1 ? " reply" : " replies") + " since start" +
        (sneeze.lastReplySecondsAgo >= 0 ? " · last " + since(sneeze.lastReplySecondsAgo) : "");
    const note = byId("sneeze-note");
    const custom = Math.abs(sneeze.threshold - sneeze.defaultThreshold) > 0.0005;
    note.hidden = !custom;
    note.textContent = custom
      ? "Custom threshold " + sneeze.threshold.toFixed(2) + " (set in Serial Monitor)."
      : "";
  }

  function showStatus(state) {
    const full = state.profile === "full";
    const servo = full || state.profile === "servo";
    const weather = full || state.profile === "weather";
    byId("servo").hidden = !servo;
    byId("weather").hidden = !weather;
    byId("auto").hidden = !full;
    byId("load").hidden = !full;
    byId("boot-info").textContent = state.resetReason
      ? "Last reset " + state.resetReason + " (" + state.resetCode + ") · Uptime " + state.uptime + " s" +
        (state.wifiSlot ? " · Wi-Fi slot " + state.wifiSlot : "")
      : "";
    byId("state").textContent = state.form + " · " + state.mode;
    byId("hardware").textContent = full
      ? "OLED " + (state.oled ? "ready" : "unavailable") +
        " · I²S " + (state.i2s ? "ready" : "unavailable") +
        " · Sneeze helper " + (state.sneeze && state.sneeze.ready ? "ready" : "unavailable")
      : "";
    showSneeze(state);
    byId("movement").textContent = servo
      ? (!state.servo ? "Servo PWM unavailable" :
        state.pulse === 0 ? "Servo waiting for a command" :
        !state.servoDriving && state.pulse === state.target ? "Signal off · Last command " + state.pulse + " µs" :
        "PWM " + state.pulse + " µs · Target " + state.target + " µs")
      : "";
    if (servo && !savedInputsLoaded) {
      byId("sunny-pulse").value = state.sunnyPulse;
      byId("rainy-pulse").value = state.rainyPulse;
      savedInputsLoaded = true;
    }

    if (weather) {
      const detail = state.weatherTime
        ? " · WMO " + state.weatherCode + " · " + new Date(state.weatherTime * 1000).toLocaleString()
        : "";
      byId("weather-state").textContent = state.weatherSource + " · " + state.weatherForm + detail;
    }
    if (full) {
      byId("load-state").textContent = state.loadRunning
        ? state.transitionsLeft + " of 12 transitions remaining"
        : "12 transitions, at least 3 seconds apart.";
    }
  }

  async function exchange(command, first = "", second = "", gradual = byId("gradual").checked ? "1" : "0") {
    if (pending) {
      if (command) {
        if (command === "stop") queuedCommands.length = 0;
        const last = queuedCommands.length - 1;
        const next = [command, first, second, gradual];
        if (last >= 0 && queuedCommands[last][0] === command) queuedCommands[last] = next;
        else queuedCommands.push(next);
      }
      return;
    }
    pending = true;
    const abort = new AbortController();
    const timer = setTimeout(() => abort.abort(), 4000);
    try {
      const options = { cache: "no-store", signal: abort.signal };
      if (command) {
        options.method = "POST";
        options.headers = { "X-Castform": "control" };
        options.body = new URLSearchParams({
          cmd: command, first, second, gradual
        });
      }
      const response = await fetch(command ? "/api/command" : "/api/status", options);
      if (!response.ok) {
        commandError = Boolean(command);
        showMessage(await response.text(), true);
        return;
      }
      const state = await response.json();
      showStatus(state);
      if (command) commandError = false;
      if (command && commandDone[command]) {
        showMessage(commandDone[command]);
        holdMessageUntil = Date.now() + 3000;
      } else if (!commandError && Date.now() >= holdMessageUntil) {
        showMessage(state.network + " · " + state.profile + " profile");
      }
    } catch {
      commandError = false;
      // Unsent clicks are stale once the connection drops; never replay them out of context.
      queuedCommands.length = 0;
      showMessage("Connection lost. Rejoin Castform Wi-Fi and reload.", true);
    } finally {
      clearTimeout(timer);
      pending = false;
      if (queuedCommands.length) exchange(...queuedCommands.shift());
    }
  }

  for (const button of document.querySelectorAll("[data-command]")) {
    button.addEventListener("click", () => exchange(button.dataset.command, pulse.value));
  }
  // Sneeze actions take no arguments; the firmware rejects extra ones.
  for (const button of document.querySelectorAll("[data-sneeze]")) {
    button.addEventListener("click", () => exchange(button.dataset.sneeze));
  }
  pulse.addEventListener("input", () => {
    byId("selected").textContent = pulse.value + " µs";
  });
  byId("endpoints").addEventListener("submit", (event) => {
    event.preventDefault();
    exchange("save", byId("sunny-pulse").value, byId("rainy-pulse").value);
  });
  exchange();
  setInterval(() => exchange(), 3000);
</script>
</body>
</html>
)CASTFORM";
