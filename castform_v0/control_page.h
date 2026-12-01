#pragma once

#include <pgmspace.h>

const char kControlPage[] PROGMEM = R"CASTFORM(<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Castform Control</title>
  <style>
    :root {
      color-scheme: light;
      font-family: system-ui, sans-serif;
      color: #182839;
      background: #eaf0f5;
    }
    body { margin: 0; min-height: 100vh; display: grid; place-items: center; }
    main {
      box-sizing: border-box;
      width: min(27rem, calc(100% - 2rem));
      margin: 1rem 0;
      padding: clamp(1rem, 5vw, 2rem);
      border: 1px solid #cedbe5;
      border-radius: 1.25rem;
      background: #fff;
    }
    h1 { margin: 0; font-size: clamp(1.5rem, 8vw, 2rem); letter-spacing: -.03em; }
    p { margin: 0; }
    #connection { margin-top: .4rem; color: #495c6e; }
    #connection[data-state="connected"] { color: #18604a; }
    #connection[data-state="unavailable"] { color: #952c26; }
    .readout {
      margin: 1.25rem 0;
      padding: .9rem 1rem;
      border-radius: .75rem;
      background: #eef4f8;
    }
    .readout span { display: block; font-size: 2.25rem; font-weight: 700; }
    fieldset { border: 0; padding: 0; margin: 0; min-width: 0; }
    fieldset:disabled { opacity: .55; }
    .presets { display: grid; grid-template-columns: 1fr 1fr; gap: .75rem; }
    button {
      min-height: 2.75rem;
      border: 1px solid #e6bc66;
      border-radius: .65rem;
      background: #fff1cf;
      color: #182839;
      font: inherit;
      font-weight: 650;
      cursor: pointer;
    }
    button[data-angle="180"] { border-color: #9cbcd5; background: #e3f0fa; }
    :focus-visible { outline: 3px solid #1b608e; outline-offset: 3px; }
    .slider-label { display: flex; justify-content: space-between; margin-top: 1.25rem; }
    input[type="range"] { box-sizing: border-box; width: 100%; margin: .4rem 0 0; accent-color: #205b83; }
    .scale { display: flex; justify-content: space-between; color: #495c6e; font-size: .85rem; }
    .mode { margin-top: 1rem; color: #495c6e; font-size: .85rem; }
  </style>
</head>
<body>
  <main>
    <h1>Castform Control</h1>
    <p id="connection" role="status">Checking connection…</p>
    <p class="readout">Commanded position <span id="position">—</span></p>
    <fieldset id="controls" disabled>
      <div class="presets">
        <button type="button" data-angle="0">Sunny</button>
        <button type="button" data-angle="180">Rainy</button>
      </div>
      <div class="slider-label">
        <label for="angle">Manual angle</label>
        <span id="selection" aria-hidden="true">90°</span>
      </div>
      <input id="angle" type="range" min="0" max="180" step="5" value="90">
      <div class="scale" aria-hidden="true"><span>0°</span><span>90°</span><span>180°</span></div>
    </fieldset>
    <p class="mode">V0.2 · Live servo control</p>
  </main>
  <script>
    const controls = document.querySelector("#controls");
    const connection = document.querySelector("#connection");
    const position = document.querySelector("#position");
    const slider = document.querySelector("#angle");
    const selection = document.querySelector("#selection");
    let queuedAngle = null;
    let sending = false;

    async function requestPosition(angle) {
      const controller = new AbortController();
      const timeout = setTimeout(() => controller.abort(), 4000);
      const options = { cache: "no-store", signal: controller.signal };
      if (angle !== undefined) {
        options.method = "POST";
        options.body = new URLSearchParams({ angle });
      }

      try {
        const response = await fetch("/api/position", options);
        if (!response.ok) {
          connection.dataset.state = "unavailable";
          connection.textContent = (await response.text()) || "Board could not handle the request.";
          return null;
        }
        const { angle: acceptedAngle } = await response.json();
        position.textContent = acceptedAngle + "°";
        connection.dataset.state = "connected";
        connection.textContent = "Connected";
        return acceptedAngle;
      } catch {
        connection.dataset.state = "unavailable";
        connection.textContent = controls.disabled
          ? "Board unreachable. Check Wi-Fi and reload."
          : "Board unreachable. Check Wi-Fi and try again.";
        return null;
      } finally {
        clearTimeout(timeout);
      }
    }

    async function sendAngle(angle) {
      queuedAngle = angle;
      if (sending) {
        return;
      }

      sending = true;
      while (queuedAngle !== null) {
        const nextAngle = queuedAngle;
        queuedAngle = null;
        await requestPosition(nextAngle);
      }
      sending = false;
    }

    function selectAngle(angle) {
      slider.value = angle;
      selection.textContent = angle + "°";
    }

    for (const button of document.querySelectorAll("[data-angle]")) {
      button.addEventListener("click", () => {
        const angle = Number(button.dataset.angle);
        selectAngle(angle);
        sendAngle(angle);
      });
    }
    slider.addEventListener("input", () => {
      selection.textContent = slider.value + "°";
    });
    slider.addEventListener("change", () => sendAngle(Number(slider.value)));

    requestPosition().then((angle) => {
      if (angle !== null) {
        selectAngle(angle);
        controls.disabled = false;
      }
    });
  </script>
</body>
</html>
)CASTFORM";
