(() => {
  const canvas = document.getElementById("overlayCanvas");
  const ctx = canvas.getContext("2d");
  const frame = document.getElementById("hudFrame");
  const caption = document.getElementById("hudCaption");

  const PALETTES = {
    blue:   ["#3B82F6", "#38D8FF"],
    cyan:   ["#06B6D4", "#67E8F9"],
    coral:  ["#FF4D5A", "#FF9E80"],
    aurora: ["#6366F1", "#2DD4BF"],
    mono:   ["#E2E8F0", "#94A3B8"],
  };

  let preset = "strands";
  let state = "listening";
  let accent = "blue";
  let phase = 0;
  let lastTs = performance.now();

  const CAPTIONS = {
    listening: "And so my fellow Americans, ask not what your country…",
    polishing: "Polishing full-context pass (beam=4) + TinyPar…",
    pasted: "Pasted cleanly — previous clipboard restored.",
  };

  function synthVoice(t, off) {
    const x = t - off;
    const syll = 0.5 + 0.5 * Math.sin(x * 7.2);
    const word = 0.5 + 0.5 * Math.sin(x * 2.1 + 0.8);
    const burst = Math.max(0, Math.sin(x * 0.95) + 0.25);
    return Math.min(0.98, Math.max(0.05, (0.14 + 0.86 * syll * syll) * (0.38 + 0.62 * word) * Math.min(1, burst)));
  }

  function stateColors() {
    const [c1, c2] = PALETTES[accent];
    if (state === "polishing") return ["#A78BFA", c2];
    if (state === "pasted") return ["#22C55E", c2];
    return [c1, c2];
  }

  function drawStrands(w, h, e, c1, c2, working) {
    const padX = 48;
    const span = w - padX * 2;
    const cy = h * 0.5;
    const maxAmp = h * 0.36 * Math.sqrt(e);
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
      ctx.shadowBlur = k === 0 ? 18 : 0;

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
    const padX = 48;
    const span = w - padX * 2;
    const cy = h * 0.5;
    const cols = 48;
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
      const amp = Math.max(3, (raw * 0.85 + e * 0.15) * taper * h * 0.39);
      const x = padX + i * step;
      ctx.lineWidth = Math.max(3, step * 0.42);
      ctx.beginPath(); ctx.moveTo(x, cy - amp); ctx.lineTo(x, cy + amp); ctx.stroke();
    }
  }

  function drawDots(w, h, c1, c2, working) {
    const count = 7;
    const center = (count - 1) / 2;
    const dotW = 14;
    const gap = 18;
    const x0 = (w - (count - 1) * (dotW + gap)) / 2;
    const cy = h * 0.5;

    for (let i = 0; i < count; i++) {
      const dist = Math.abs(i - center);
      const lvl = working
        ? 0.18 + 0.72 * Math.max(0, Math.sin(phase * 5.2 - i * 0.72)) ** 2
        : state === "pasted" ? 0.25 : synthVoice(phase, dist * 0.09);
      const half = Math.max(dotW * 0.5, h * 0.38 * lvl);
      const x = x0 + i * (dotW + gap);
      ctx.strokeStyle = dist < 1.5 ? c1 : c2;
      ctx.lineWidth = dotW;
      ctx.lineCap = "round";
      ctx.shadowColor = c1;
      ctx.shadowBlur = 14;
      ctx.beginPath(); ctx.moveTo(x, cy - half + dotW * 0.5); ctx.lineTo(x, cy + half - dotW * 0.5); ctx.stroke();
      ctx.shadowBlur = 0;
    }
  }

  function drawOrb(w, h, e, c1, c2, working) {
    const cx = w * 0.5, cy = h * 0.5, br = h * 0.30;
    const r = br + e * br * 0.42 + (0.5 + 0.5 * Math.sin(phase * 2.5)) * 3;
    ctx.strokeStyle = c1;
    ctx.lineWidth = 3;
    ctx.shadowColor = c1;
    ctx.shadowBlur = 20;
    ctx.beginPath(); ctx.arc(cx, cy, r, 0, Math.PI * 2); ctx.stroke();
    ctx.shadowBlur = 0;

    const a = phase * (working ? 3.2 : 1.4);
    ctx.strokeStyle = c2; ctx.lineWidth = 2.5;
    ctx.beginPath(); ctx.arc(cx, cy, br * 0.8, a, a + (state === "pasted" ? Math.PI * 2 : Math.PI * 1.16)); ctx.stroke();

    ctx.fillStyle = c2;
    ctx.beginPath(); ctx.arc(cx + Math.cos(a) * r, cy + Math.sin(a) * r, 4.5, 0, Math.PI * 2); ctx.fill();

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
    const cx = w * 0.5, cy = h * 0.5, rBase = h * 0.28;
    const spin = phase * (working ? 1.6 : 0.45);
    ctx.strokeStyle = "rgba(148,163,184,0.22)"; ctx.lineWidth = 1.2;
    ctx.beginPath(); ctx.arc(cx, cy, rBase * 1.32, 0, Math.PI * 2); ctx.stroke();

    ctx.strokeStyle = c2; ctx.lineWidth = 2;
    ctx.beginPath(); ctx.arc(cx, cy, rBase * 0.78, -spin * 1.8, -spin * 1.8 + Math.PI * 1.25); ctx.stroke();

    const spokes = 28;
    for (let i = 0; i < spokes; i++) {
      const ang = spin + (i / spokes) * Math.PI * 2;
      const lvl = working
        ? 0.25 + 0.55 * (0.5 + 0.5 * Math.sin(phase * 5 - i * 0.48))
        : state === "pasted" ? 0.35 : synthVoice(phase, (i / spokes) * 1.6);
      const r0 = rBase * 0.90;
      const r1 = r0 + rBase * (0.16 + 0.48 * lvl);
      ctx.strokeStyle = i % 4 === 0 ? c2 : c1;
      ctx.lineWidth = 2.6;
      ctx.lineCap = "round";
      ctx.beginPath();
      ctx.moveTo(cx + Math.cos(ang) * r0, cy + Math.sin(ang) * r0);
      ctx.lineTo(cx + Math.cos(ang) * r1, cy + Math.sin(ang) * r1);
      ctx.stroke();
    }
    ctx.fillStyle = c2;
    ctx.beginPath(); ctx.arc(cx, cy, 4 + e * 4, 0, Math.PI * 2); ctx.fill();
  }

  function tick(ts) {
    const dt = Math.min(0.05, Math.max(0.001, (ts - lastTs) / 1000));
    lastTs = ts;
    phase += dt;

    const w = canvas.width, h = canvas.height;
    ctx.clearRect(0, 0, w, h);
    const [c1, c2] = stateColors();
    const working = state === "polishing";
    const e = working ? 0.38 : state === "pasted" ? 0.22 : synthVoice(phase, 0);

    frame.style.borderColor = c1 + "88";
    caption.textContent = CAPTIONS[state];
    caption.style.color = state === "pasted" ? "#86EFAC" : state === "polishing" ? "#DDD6FE" : "#CBD5E1";

    if (preset === "strands") drawStrands(w, h, e, c1, c2, working);
    else if (preset === "waveform") drawWaveform(w, h, e, c1, c2, working);
    else if (preset === "dots") drawDots(w, h, c1, c2, working);
    else if (preset === "orb") drawOrb(w, h, e, c1, c2, working);
    else if (preset === "radial") drawRadial(w, h, e, c1, c2, working);

    requestAnimationFrame(tick);
  }

  document.querySelectorAll("[data-preset]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-preset]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      preset = btn.dataset.preset;
    });
  });

  document.querySelectorAll("[data-state]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-state]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      state = btn.dataset.state;
    });
  });

  document.querySelectorAll("[data-accent]").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll("[data-accent]").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      accent = btn.dataset.accent;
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

  requestAnimationFrame(tick);
})();
