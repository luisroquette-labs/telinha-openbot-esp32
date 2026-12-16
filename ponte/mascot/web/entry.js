import { render } from "@solidjs/web";
import { PlushBot } from "@norbert_bodziony/bloub/plush";
import { BloubBot, POSES } from "@norbert_bodziony/bloub";
window.renderMascot = (p) => new Promise((resolve) => {
  const el = document.getElementById("m");
  el.innerHTML = "";
  const props = { size: p.size, shape: p.shape, color: p.color, expression: p.expression, state: p.state ?? "idle", frozenAt: (POSES[p.state ?? "idle"] ?? 0) + (p.t ?? 0) };
  render(() => (p.style === "flat" ? BloubBot(props) : PlushBot(props)), el);
  const done = () => {
    const imgs = [...el.querySelectorAll("image")];
    Promise.all(imgs.map((i) => new Promise((r) => { const im = new Image(); im.onload = im.onerror = r; im.src = i.getAttribute("href"); })))
      .then(() => requestAnimationFrame(() => requestAnimationFrame(() => setTimeout(resolve, 150))));
  };
  setTimeout(done, 50);
});
