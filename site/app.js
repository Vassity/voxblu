(() => {
  const root = document.documentElement;
  const canvas = document.getElementById("overlayCanvas");
  const ctx = canvas.getContext("2d");
  const bluCanvas = document.getElementById("hudBlu");
  const bluCtx = bluCanvas.getContext("2d");
  const brandCanvas = document.getElementById("brandBlu");
  const brandCtx = brandCanvas.getContext("2d");
  const frame = document.getElementById("hudFrame");
  const caption = document.getElementById("hudCaption");
  const hudBadge = document.getElementById("hudBadge");
  const hudTimer = document.getElementById("hudTimer");
  const studioBtn = document.getElementById("studioSizeBtn");
  const themeBtn = document.getElementById("themeToggle");
  const themeIcon = document.getElementById("themeIcon");
  const themeLabel = document.getElementById("themeLabel");

  const PALETTES = {
    dark: {
      blue:   ["#3B9EFF", "#88DAFF", "#0B121C"],
      cyan:   ["#24C2B0", "#7DECCB", "#0A1816"],
      coral:  ["#F2776B", "#FCB892", "#1D0E0D"],
      aurora: ["#45C88C", "#F4C96B", "#0C1A13"],
      mono:   ["#F5F2EB", "#BEB8AE", "#141519"],
      ok: "#4CD4A0",
      polishing: "#F4C16A",
      text: "#F5F2EB",
    },
    light: {
      blue:   ["#1B72CC", "#0E94D8", "#FFFDF9"],
      cyan:   ["#0F7E73", "#1BA385", "#FFFDF9"],
      coral:  ["#C84642", "#DC6B3C", "#FFFDF9"],
      aurora: ["#1E8255", "#BA7E16", "#FFFDF9"],
      mono:   ["#23201D", "#635C56", "#FFFDF9"],
      ok: "#168A62",
      polishing: "#9A5D06",
      text: "#1E1B18",
    },
  };

  let theme = "dark";
  let preset = "strands";
  let state = "listening";
  let accent = "blue";
  let hudVis = "always-on";
  let studioSize = false;
  let profile = "live-flow";
  let phase = 0;
  let lastTs = performance.now();

  const STREAM_WORDS = [
    "Keep", "the", "floating", "HUD", "always", "visible", "while", "you",
    "record", "a", "demo", "and", "watch", "every", "word", "stream",
    "live", "right", "on", "screen", "without", "leaving", "your", "flow."
  ];

  const CAPTIONS = {
    paused: "Paused — press Resume to keep speaking, or Stop to finish.",
    polishing: "Polishing full-context pass (beam=4) + TinyPar…",
    pasted: "Pasted cleanly — previous clipboard restored.",
  };

  function liveRollingCaption(t) {
    const count = (Math.floor(t * 2.4) % (STREAM_WORDS.length + 3)) + 1;
    const shown = STREAM_WORDS.slice(0, Math.min(count, STREAM_WORDS.length));
    const maxWords = studioSize ? 18 : 9;
    if (shown.length <= maxWords) return shown.join(" ");
    return "… " + shown.slice(shown.length - maxWords).join(" ");
  }

  function synthVoice(t, off) {
    const x = t - off;
    const syll = 0.5 + 0.5 * Math.sin(x * 7.2);
    const word = 0.5 + 0.5 * Math.sin(x * 2.1 + 0.8);
    const burst = Math.max(0, Math.sin(x * 0.95) + 0.25);
    return Math.min(0.98, Math.max(0.05, (0.14 + 0.86 * syll * syll) * (0.38 + 0.62 * word) * Math.min(1, burst)));
  }

  function stateColors() {
    const pal = PALETTES[theme];
    const [c1, c2, onAccent] = pal[accent];
    if (state === "paused") return [pal.polishing, "#88838C", theme === "dark" ? "#1C1406" : "#FFFDF9"];
    if (state === "polishing") return [pal.polishing, c2, theme === "dark" ? "#1C1406" : "#FFFDF9"];
    if (state === "pasted") return [pal.ok, c2, theme === "dark" ? "#0B1A14" : "#FFFDF9"];
    return [c1, c2, onAccent];
  }

  function drawBlu(targetCtx, w, h, e, st, c1, c2, eyeCol) {
    targetCtx.clearRect(0, 0, w, h);
    const s = Math.min(w, h);
    const cx = w * 0.5;
    const bob = st === "listening"
      ? Math.sin(phase * 5.2) * (s * 0.024 + e * s * 0.03)
      : st === "pasted"
      ? -Math.abs(Math.sin(phase * 4.5)) * (s * 0.03)
      : Math.sin(phase * 1.9) * (s * 0.018);
    const y0 = h * 0.54 + bob;
    const r = s * 0.29;
    const bw = r * 1.56;
    const bh = r * 1.38;

    targetCtx.lineCap = "round";
    targetCtx.lineJoin = "round";

    // Side acoustic wave arcs while listening
    if (st === "listening") {
      targetCtx.strokeStyle = c2;
      targetCtx.globalAlpha = 0.45 + 0.45 * e;
      targetCtx.lineWidth = Math.max(2, s * 0.052);
      const wr = r * (1.18 + 0.16 * e);
      targetCtx.beginPath();
      targetCtx.arc(cx, y0, wr, -0.52, 0.52);
      targetCtx.stroke();
      targetCtx.beginPath();
      targetCtx.arc(cx, y0, wr, Math.PI - 0.52, Math.PI + 0.52);
      targetCtx.stroke();
      targetCtx.globalAlpha = 1;
    }

    // Top droplet stem & tip
    const crestY = y0 - bh * 0.5 - r * 0.16;
    targetCtx.strokeStyle = c1;
    targetCtx.lineWidth = Math.max(2, s * 0.06);
    targetCtx.beginPath();
    targetCtx.moveTo(cx, y0 - bh * 0.42);
    targetCtx.lineTo(cx, crestY);
    targetCtx.stroke();

    targetCtx.fillStyle = st === "polishing" ? PALETTES[theme].polishing : c2;
    targetCtx.beginPath();
    targetCtx.arc(cx, crestY - s * 0.025, Math.max(2.5, s * 0.058), 0, Math.PI * 2);
    targetCtx.fill();

    // Rounded pill body
    targetCtx.strokeStyle = c1;
    targetCtx.lineWidth = bh;
    targetCtx.beginPath();
    targetCtx.moveTo(cx - bw * 0.22, y0);
    targetCtx.lineTo(cx + bw * 0.22, y0);
    targetCtx.stroke();

    // Subtle sheen highlight
    targetCtx.strokeStyle = "rgba(255,255,255,0.28)";
    targetCtx.lineWidth = Math.max(1.5, s * 0.04);
    targetCtx.beginPath();
    targetCtx.moveTo(cx - r * 0.28, y0 - bh * 0.30);
    targetCtx.lineTo(cx + r * 0.14, y0 - bh * 0.30);
    targetCtx.stroke();

    // Orbiting spark when polishing
    if (st === "polishing") {
      const a = phase * 3.4;
      targetCtx.fillStyle = PALETTES[theme].polishing;
      targetCtx.beginPath();
      targetCtx.arc(cx + Math.cos(a) * r * 1.18, y0 + Math.sin(a) * r * 0.90, Math.max(3, s * 0.065), 0, Math.PI * 2);
      targetCtx.fill();
    }

    // Expressive eyes & mouth
    const eyeDx = r * 0.34;
    const eyeY = y0 - r * 0.06;
    const esw = Math.max(2, s * 0.062);
    targetCtx.strokeStyle = eyeCol;
    targetCtx.fillStyle = eyeCol;
    targetCtx.lineWidth = esw;

    const blinking = st === "idle" && (phase % 4.4) > 4.24;
    if (st === "pasted") {
      const er = r * 0.14;
      targetCtx.beginPath();
      targetCtx.moveTo(cx - eyeDx - er, eyeY + er * 0.45);
      targetCtx.lineTo(cx - eyeDx, eyeY - er * 0.55);
      targetCtx.lineTo(cx - eyeDx + er, eyeY + er * 0.45);
      targetCtx.moveTo(cx + eyeDx - er, eyeY + er * 0.45);
      targetCtx.lineTo(cx + eyeDx, eyeY - er * 0.55);
      targetCtx.lineTo(cx + eyeDx + er, eyeY + er * 0.45);
      targetCtx.stroke();
      targetCtx.beginPath();
      targetCtx.arc(cx, y0 + r * 0.04, r * 0.24, 0.3, Math.PI - 0.3);
      targetCtx.stroke();
    } else if (st === "polishing") {
      const er = r * 0.14;
      targetCtx.beginPath();
      targetCtx.moveTo(cx - eyeDx - er, eyeY);
      targetCtx.lineTo(cx - eyeDx + er, eyeY);
      targetCtx.moveTo(cx + eyeDx - er, eyeY);
      targetCtx.lineTo(cx + eyeDx + er, eyeY);
      targetCtx.moveTo(cx - r * 0.10, y0 + r * 0.20);
      targetCtx.lineTo(cx + r * 0.10, y0 + r * 0.20);
      targetCtx.stroke();
    } else if (blinking) {
      const er = r * 0.13;
      targetCtx.beginPath();
      targetCtx.moveTo(cx - eyeDx - er, eyeY);
      targetCtx.lineTo(cx - eyeDx + er, eyeY);
      targetCtx.moveTo(cx + eyeDx - er, eyeY);
      targetCtx.lineTo(cx + eyeDx + er, eyeY);
      targetCtx.stroke();
    } else {
      const eh = st === "listening" ? r * 0.10 : r * 0.065;
      targetCtx.beginPath();
      targetCtx.moveTo(cx - eyeDx, eyeY - eh);
      targetCtx.lineTo(cx - eyeDx, eyeY + eh);
      targetCtx.moveTo(cx + eyeDx, eyeY - eh);
      targetCtx.lineTo(cx + eyeDx, eyeY + eh);
      targetCtx.stroke();
      if (st === "listening" && e > 0.35) {
        targetCtx.beginPath();
        targetCtx.arc(cx, y0 + r * 0.22, r * (0.08 + e * 0.06), 0, Math.PI * 2);
        targetCtx.fill();
      } else {
        targetCtx.lineWidth = esw * 0.72;
        targetCtx.beginPath();
        targetCtx.arc(cx, y0 + r * 0.06, r * 0.17, 0.35, Math.PI - 0.35);
        targetCtx.stroke();
      }
    }
  }

  function drawStrands(w, h, e, c1, c2, working) {
    const padX = 16;
    const span = w - padX * 2;
    const cy = h * 0.5;
    const maxAmp = h * 0.38 * Math.sqrt(e);
    const speeds = [2.8, -2.1, 3.4];
    const freqs = [1.15, 1.65, 2.15];
    const weights = [1.0, 0.72, 0.48];
    const widths = [3.6, 2.3, 1.5];
    const mul = working ? 1.7 : state === "pasted" ? 0.65 : 1.0;

    for (let k = 0; k < 3; k++) {
      ctx.beginPath();
      const grad = ctx.createLinearGradient(padX, 0, padX + span, 0);
      grad.addColorStop(0, "transparent");
      grad.addColorStop(0.2, k === 0 ? c1 : c2);
      grad.addColorStop(0.8, k === 0 ? c2 : c1);
      grad.addColorStop(1, "transparent");
      ctx.strokeStyle = grad;
      ctx.lineWidth = widths[k];
      ctx.lineCap = "round";
      ctx.shadowColor = c1;
      ctx.shadowBlur = k === 0 && theme === "dark" ? 14 : 0;

      for (let i = 0; i <= 80; i++) {
        const t = i / 80;
        const env = Math.sin(Math.PI * t) ** 2;
        const ph = phase * speeds[k] * mul;
        const y = cy + maxAmp * weights[k] * env * (Math.sin(2 * Math.PI * freqs[k] * t + ph) + 0.25 * Math.sin(2 * Math.PI * freqs[k] * 1.6 * t - ph * 1.3)) / 1.25;
        const x = padX + t * span;
        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      }
      ctx.stroke();
      ctx.shadowBlur = 0;
    }
  }

  function drawWaveform(w, h, e, c1, c2, working) {
    const padX = 16;
    const span = w - padX * 2;
    const cy = h * 0.5;
    const cols = 44;
    const step = span / (cols - 1);
    const grad = ctx.createLinearGradient(padX, 0, padX + span, 0);
    grad.addColorStop(0, c1); grad.addColorStop(0.5, c2); grad.addColorStop(1, c1);
    ctx.strokeStyle = grad;
    ctx.lineCap = "round";

    for (let i = 0; i < cols; i++) {
      const t = i / (cols - 1);
      const taper = Math.min(1, t * 7, (1 - t) * 7);
      const raw = working
        ? 0.16 + 0.44 * (0.5 + 0.5 * Math.sin(phase * 3.8 - t * Math.PI * 3.5)) ** 2
        : state === "pasted" ? 0.18 : synthVoice(phase, (1 - t) * 2.1);
      const amp = Math.max(3, (raw * 0.85 + e * 0.15) * taper * h * 0.41);
      const x = padX + i * step;
      ctx.lineWidth = Math.max(3, step * 0.44);
      ctx.beginPath(); ctx.moveTo(x, cy - amp); ctx.lineTo(x, cy + amp); ctx.stroke();
    }
  }

  function drawDots(w, h, c1, c2, working) {
    const count = 7;
    const center = (count - 1) / 2;
    const dotW = 12;
    const gap = 16;
    const x0 = (w - (count - 1) * (dotW + gap)) / 2;
    const cy = h * 0.5;

    for (let i = 0; i < count; i++) {
      const dist = Math.abs(i - center);
      const lvl = working
        ? 0.18 + 0.72 * Math.max(0, Math.sin(phase * 5.2 - i * 0.72)) ** 2
        : state === "pasted" ? 0.25 : synthVoice(phase, dist * 0.09);
      const half = Math.max(dotW * 0.5, h * 0.40 * lvl);
      const x = x0 + i * (dotW + gap);
      ctx.strokeStyle = dist < 1.5 ? c1 : c2;
      ctx.lineWidth = dotW;
      ctx.lineCap = "round";
      ctx.shadowColor = c1;
      ctx.shadowBlur = theme === "dark" ? 12 : 0;
      ctx.beginPath(); ctx.moveTo(x, cy - half + dotW * 0.5); ctx.lineTo(x, cy + half - dotW * 0.5); ctx.stroke();
      ctx.shadowBlur = 0;
    }
  }

  function drawOrb(w, h, e, c1, c2, working) {
    const cx = w * 0.5, cy = h * 0.5, br = Math.min(w, h) * 0.29;
    const r = br + e * br * 0.36 + (0.5 + 0.5 * Math.sin(phase * 2.5)) * 2.5;
    ctx.strokeStyle = c1;
    ctx.lineWidth = 3.2;
    ctx.shadowColor = c1;
    ctx.shadowBlur = theme === "dark" ? 18 : 0;
    ctx.beginPath(); ctx.arc(cx, cy, r, 0, Math.PI * 2); ctx.stroke();
    ctx.shadowBlur = 0;

    const a = phase * (working ? 3.2 : 1.4);
    ctx.strokeStyle = c2; ctx.lineWidth = 2.6;
    ctx.beginPath(); ctx.arc(cx, cy, br * 0.8, a, a + (state === "pasted" ? Math.PI * 2 : Math.PI * 1.16)); ctx.stroke();

    ctx.fillStyle = c2;
    ctx.beginPath(); ctx.arc(cx + Math.cos(a) * r, cy + Math.sin(a) * r, 4.8, 0, Math.PI * 2); ctx.fill();

    ctx.strokeStyle = c2; ctx.lineWidth = 2.4; ctx.beginPath();
    for (let i = 0; i <= 32; i++) {
      const t = i / 32;
      const env = Math.sin(Math.PI * t);
      const x = cx - br * 0.6 + t * br * 1.2;
      const y = cy + Math.sqrt(e) * br * 0.45 * env * Math.sin(Math.PI * 3 * t + phase * 4);
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    }
    ctx.stroke();
  }

  function drawRadial(w, h, e, c1, c2, working) {
    const cx = w * 0.5, cy = h * 0.5, rBase = Math.min(w, h) * 0.28;
    const spin = phase * (working ? 1.6 : 0.45);
    ctx.strokeStyle = theme === "dark" ? "rgba(245,242,235,0.20)" : "rgba(30,27,24,0.22)";
    ctx.lineWidth = 1.4;
    ctx.beginPath(); ctx.arc(cx, cy, rBase * 1.32, 0, Math.PI * 2); ctx.stroke();

    ctx.strokeStyle = c2; ctx.lineWidth = 2.2;
    ctx.beginPath(); ctx.arc(cx, cy, rBase * 0.78, -spin * 1.8, -spin * 1.8 + Math.PI * 1.25); ctx.stroke();

    const spokes = 24;
    for (let i = 0; i < spokes; i++) {
      const ang = spin + (i / spokes) * Math.PI * 2;
      const lvl = working
        ? 0.25 + 0.55 * (0.5 + 0.5 * Math.sin(phase * 5 - i * 0.52))
        : state === "pasted" ? 0.35 : synthVoice(phase, (i / spokes) * 1.6);
      const r0 = rBase * 0.90;
      const r1 = r0 + rBase * (0.16 + 0.44 * lvl);
      ctx.strokeStyle = i % 4 === 0 ? c2 : c1;
      ctx.lineWidth = 2.8;
      ctx.lineCap = "round";
      ctx.beginPath();
      ctx.moveTo(cx + Math.cos(ang) * r0, cy + Math.sin(ang) * r0);
      ctx.lineTo(cx + Math.cos(ang) * r1, cy + Math.sin(ang) * r1);
      ctx.stroke();
    }
    ctx.fillStyle = c2;
    ctx.beginPath(); ctx.arc(cx, cy, 4.5 + e * 4, 0, Math.PI * 2); ctx.fill();
  }

  function resizeOverlayCanvas() {
    const isOrb = preset === "orb" || preset === "radial";
    frame.classList.toggle("orb-mode", isOrb);
    frame.classList.toggle("studio-mode", studioSize && !isOrb);
    canvas.width = isOrb ? 220 : 700;
    canvas.height = isOrb ? 180 : 84;
  }

  function tick(ts) {
    const dt = Math.min(0.05, Math.max(0.001, (ts - lastTs) / 1000));
    lastTs = ts;
    phase += dt;

    const w = canvas.width, h = canvas.height;
    ctx.clearRect(0, 0, w, h);
    const [c1, c2, onAccent] = stateColors();
    const working = state === "polishing";
    const paused = state === "paused";
    const e = working ? 0.38 : paused ? 0.10 : state === "pasted" ? 0.22 : synthVoice(phase, 0);

    const [bc1, bc2, bon] = PALETTES[theme][accent];
    drawBlu(brandCtx, brandCanvas.width, brandCanvas.height, 0.08, "idle", bc1, bc2, bon);
    drawBlu(bluCtx, bluCanvas.width, bluCanvas.height, e, paused ? "polishing" : state, c1, c2, onAccent);

    const visLabel = hudVis === "always-on" ? "Always On" : "On Speak";
    if (hudBadge) hudBadge.textContent = paused ? "Paused" : state === "pasted" ? "Pasted" : visLabel;
    const secs = Math.floor(phase) % 59;
    const words = Math.min(STREAM_WORDS.length, (Math.floor(phase * 2.4) % (STREAM_WORDS.length + 3)) + 1);
    if (hudTimer) hudTimer.textContent = state === "listening" ? `0:${String(secs).padStart(2, "0")} · ${words}w` : profile;

    if (state === "listening") {
      caption.textContent = liveRollingCaption(phase);
      caption.style.color = PALETTES[theme].text;
    } else {
      caption.textContent = CAPTIONS[state] || "";
      caption.style.color = state === "pasted" ? PALETTES[theme].ok : PALETTES[theme].polishing;
    }

    if (preset === "strands") drawStrands(w, h, e, c1, c2, working);
    else if (preset === "waveform") drawWaveform(w, h, e, c1, c2, working);
    else if (preset === "dots") drawDots(w, h, c1, c2, working);
    else if (preset === "orb") drawOrb(w, h, e, c1, c2, working);
    else if (preset === "radial") drawRadial(w, h, e, c1, c2, working);

    requestAnimationFrame(tick);
  }

  themeBtn.addEventListener("click", () => {
    theme = theme === "dark" ? "light" : "dark";
    root.dataset.theme = theme;
    themeIcon.textContent = theme === "dark" ? "☾" : "☀";
    themeLabel.textContent = theme === "dark" ? "Midnight" : "Warm Paper";
  });

  document.querySelectorAll("[data-preset]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-preset]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      preset = btn.dataset.preset;
      resizeOverlayCanvas();
    });
  });

  document.querySelectorAll("[data-state]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-state]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      state = btn.dataset.state;
    });
  });

  document.querySelectorAll("[data-vis]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-vis]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      hudVis = btn.dataset.vis;
    });
  });

  if (studioBtn) {
    studioBtn.addEventListener("click", () => {
      studioSize = !studioSize;
      studioBtn.classList.toggle("active", studioSize);
      resizeOverlayCanvas();
    });
  }

  document.querySelectorAll("[data-profile]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-profile]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      profile = btn.dataset.profile;
      const alwaysOn = profile === "live-flow" || profile === "studio";
      hudVis = alwaysOn ? "always-on" : "on-speak";
      document.querySelectorAll("[data-vis]").forEach((b) => b.classList.toggle("active", b.dataset.vis === hudVis));
      studioSize = profile === "studio";
      if (studioBtn) studioBtn.classList.toggle("active", studioSize);
      if (studioSize && (preset === "orb" || preset === "radial")) {
        preset = "strands";
        document.querySelectorAll("[data-preset]").forEach((b) => b.classList.toggle("active", b.dataset.preset === "strands"));
      }
      state = "listening";
      document.querySelectorAll("[data-state]").forEach((b) => b.classList.toggle("active", b.dataset.state === "listening"));
      resizeOverlayCanvas();
    });
  });

  document.querySelectorAll("[data-accent]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-accent]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      accent = btn.dataset.accent;
      root.dataset.accent = accent;
    });
  });

  document.querySelectorAll("[data-copy]").forEach((btn) => {
    btn.addEventListener("click", async () => {
      try {
        await navigator.clipboard.writeText(btn.dataset.copy);
        const orig = btn.textContent;
        btn.textContent = "Copied!";
        setTimeout(() => (btn.textContent = orig), 1400);
      } catch {
        btn.textContent = "Select & Copy";
      }
    });
  });

  resizeOverlayCanvas();
  requestAnimationFrame(tick);
})();
