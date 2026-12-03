const $ = (s) => document.querySelector(s),
  p = (n) => String(n).padStart(2, "0");
const TOL = 15,
  PRAZO = 60,
  NOW = new Date(),
  NM = NOW.getHours() * 60 + NOW.getMinutes(),
  DOW = NOW.getDay();
const DN = ["D", "S", "T", "Q", "Q", "S", "S"],
  ALL = [0, 1, 2, 3, 4, 5, 6];
const tm = (h) => +h.slice(0, 2) * 60 + +h.slice(3),
  fm = (m) => p((m / 60) | 0) + ":" + p(m % 60);
const LBL = {
  agendado: "Agendado",
  pendente: "Pendente",
  confirmado: "Confirmado",
  atrasado: "Atrasado",
  nao_confirmado: "Não confirmado",
};
const tag = (s) => `<span class="tag s-${s}">${LBL[s]}</span>`;
let meds = [
  { id: 1, nome: "Losartana", g: 1, h: ["08:00", "20:00"], d: ALL, on: true },
  {
    id: 2,
    nome: "Metformina",
    g: 2,
    h: ["07:30", "13:00", "19:30"],
    d: ALL,
    on: true,
  },
  { id: 3, nome: "Sinvastatina", g: 3, h: ["21:30"], d: ALL, on: true },
  { id: 4, nome: "Vitamina D", g: 4, h: ["09:00"], d: [1, 3, 5], on: true },
];
let conf = {},
  nid = 5,
  demoUsed = false;
// confirmações de hoje já ocorridas (demo)
meds.forEach((m) =>
  m.h.forEach((h) => {
    const t = tm(h);
    if (t + PRAZO < NM - 30 && m.d.includes(DOW))
      conf[m.id + h] = t + ((m.id * 4) % 11) + 1;
  }),
);

const occ = () =>
  meds
    .filter((m) => m.on && m.d.includes(DOW))
    .flatMap((m) => m.h.map((h) => ({ k: m.id + h, m, h, t: tm(h) })))
    .sort((a, b) => a.t - b.t);
function st(o) {
  const c = conf[o.k];
  if (c != null) return c - o.t > TOL ? "atrasado" : "confirmado";
  if (NM < o.t) return "agendado";
  return NM < o.t + PRAZO ? "pendente" : "nao_confirmado";
}

function past() {
  const r = [];
  for (let d = 1; d <= 6; d++) {
    const dt = new Date(NOW);
    dt.setDate(dt.getDate() - d);
    meds
      .filter((m) => m.id < 5)
      .forEach((m) => {
        if (!m.d.includes(dt.getDay())) return;
        m.h.forEach((h, i) => {
          const x = (d * 7 + m.id * 3 + i * 5) % 10,
            t = tm(h);
          let s = "confirmado",
            c = t + 2 + (x % 6);
          if (x >= 9) {
            s = "nao_confirmado";
            c = null;
          } else if (x >= 7) {
            s = "atrasado";
            c = t + 22 + x * 2;
          }
          r.push({ dt, m, h, s, c });
        });
      });
  }
  return r;
}
const PAST = past();
const dstr = (d) =>
  d.toLocaleDateString("pt-BR", {
    weekday: "short",
    day: "2-digit",
    month: "2-digit",
  });
const todayRows = () =>
  occ()
    .map((o) => ({ dt: NOW, m: o.m, h: o.h, s: st(o), c: conf[o.k] }))
    .filter((r) => r.s !== "agendado");

// ambiente
const T = Array.from(
  { length: 24 },
  (_, i) =>
    +(
      25.5 +
      2.2 * Math.sin(((i - 9) / 24) * 6.28) +
      ((i * 7) % 5) * 0.12
    ).toFixed(1),
);
const U = Array.from({ length: 24 }, (_, i) =>
  Math.round(55 - 6 * Math.sin(((i - 9) / 24) * 6.28) + ((i * 5) % 4)),
);
function spark(a, c) {
  const mn = Math.min(...a),
    mx = Math.max(...a),
    r = mx - mn || 1;
  const pts = a
    .map(
      (v, i) =>
        `${((i / (a.length - 1)) * 300).toFixed(1)},${(70 - ((v - mn) / r) * 60).toFixed(1)}`,
    )
    .join(" ");
  return `<svg class="sp" viewBox="0 0 300 75" preserveAspectRatio="none" role="img" aria-label="Últimas 24 horas"><polyline points="${pts}" fill="none" stroke="${c}" stroke-width="2.5" vector-effect="non-scaling-stroke"/></svg>`;
}
function renderEnv() {
  const lt = +$("#lt").value,
    lu = +$("#lu").value,
    t = T[23],
    u = U[23];
  const ok = (v, l) =>
    v > l
      ? `<span class="tag s-nao_confirmado">Acima do limite</span>`
      : `<span class="tag s-confirmado">Dentro do limite</span>`;
  $("#env").innerHTML =
    `<div class="panel"><h2>Temperatura interna</h2><div class="big">${t.toFixed(1)} °C</div><p class="sub">${ok(t, lt)} · mín ${Math.min(...T)} · máx ${Math.max(...T)}</p>${spark(T, "var(--drawer-1)")}<small class="sub">Últimas 24 horas</small></div>
 <div class="panel"><h2>Umidade interna</h2><div class="big">${u} %</div><p class="sub">${ok(u, lu)} · mín ${Math.min(...U)} · máx ${Math.max(...U)}</p>${spark(U, "var(--drawer-2)")}<small class="sub">Últimas 24 horas</small></div>`;
  renderAlerts();
}

function renderDrawers() {
  const O = occ();
  $("#drawers").innerHTML = [1, 2, 3, 4]
    .map((g) => {
      const os = O.filter((o) => o.m.g === g),
        act = os.find((o) => st(o) === "pendente"),
        nx = act || os.find((o) => st(o) === "agendado"),
        ms =
          [
            ...new Set(
              meds.filter((m) => m.g === g && m.on).map((m) => m.nome),
            ),
          ].join(", ") || "Vazia";
      const info = act
        ? `Alerta agora desde ${act.h}`
        : nx
          ? `Próxima dose às ${nx.h}`
          : os.length
            ? "Sem mais doses hoje"
            : "Sem doses hoje";
      return `<div class="drawer${act ? " alert" : ""}" style="--c:var(--drawer-${g})"><h3>Gaveta ${g}<span class="led" title="${act ? "LED piscando" : "LED apagado"}"></span></h3><div class="med">${ms}</div><div class="nx">${info}</div></div>`;
    })
    .join("");
}

function renderOcc() {
  const O = occ();
  $("#occ").innerHTML = O.length
    ? O.map((o) => {
        const s = st(o),
          c = conf[o.k];
        return `<div class="row"><span class="t">${o.h}</span><span class="m">${o.m.nome}<small>Gaveta ${o.m.g}${c != null ? " · confirmado às " + fm(c) : ""}</small></span>${tag(s)}${s === "pendente" || s === "nao_confirmado" ? `<button class="btn" data-k="${o.k}" aria-label="Confirmar ${o.m.nome} às ${o.h}">Confirmar</button>` : ""}</div>`;
      }).join("")
    : '<p class="empty">Nenhuma dose programada para hoje.</p>';
}

function renderAlerts() {
  const a = [];
  todayRows()
    .filter((r) => r.s === "nao_confirmado")
    .forEach((r) =>
      a.push(`Gaveta ${r.m.g}: ${r.m.nome} das ${r.h} não foi confirmado.`),
    );
  if (T[23] > +$("#lt").value) a.push("Temperatura interna acima do limite.");
  if (U[23] > +$("#lu").value) a.push("Umidade interna acima do limite.");
  $("#alerts").innerHTML = a.length
    ? a
        .map(
          (x) =>
            `<div class="row"><span class="tag s-nao_confirmado">Atenção</span><span class="m">${x}</span></div>`,
        )
        .join("")
    : '<p class="empty">Nenhum alerta. Tudo certo por enquanto.</p>';
}

function renderKPIs() {
  const all = [...PAST.map((r) => r.s), ...todayRows().map((r) => r.s)].filter(
    (s) => s !== "pendente",
  );
  const ok = all.filter((s) => s === "confirmado").length,
    late = all.filter((s) => s === "atrasado").length,
    miss = all.filter((s) => s === "nao_confirmado").length;
  const pend = occ().filter((o) =>
    ["pendente", "agendado"].includes(st(o)),
  ).length;
  const k = [
    [
      all.length ? Math.round((ok / all.length) * 100) + "%" : "–",
      "Confirmadas no prazo (7 dias)",
    ],
    [pend, "Doses restantes hoje"],
    [late + miss, "Atrasadas ou não confirmadas (7 dias)"],
    [T[23].toFixed(1) + " °C · " + U[23] + "%", "Temperatura e umidade agora"],
  ];
  $("#kpis").innerHTML = k
    .map(([v, l]) => `<div class="kpi"><b>${v}</b><span>${l}</span></div>`)
    .join("");
}

function renderMeds() {
  $("#mt").innerHTML = meds
    .map(
      (m) =>
        `<tr><td>${m.nome}</td><td><span class="tag" style="color:var(--drawer-${m.g})">Gaveta ${m.g}</span></td><td>${m.h.join(", ")}</td><td>${m.d.length === 7 ? "Todos os dias" : m.d.map((d) => ["dom", "seg", "ter", "qua", "qui", "sex", "sáb"][d]).join(", ")}</td><td><input type="checkbox" data-m="${m.id}" ${m.on ? "checked" : ""} aria-label="Ativar ${m.nome}"></td></tr>`,
    )
    .join("");
}

function renderHist() {
  const f = $("#hf").value;
  const rows = [...todayRows(), ...PAST].filter((r) => !f || r.s === f);
  $("#ht").innerHTML = rows.length
    ? rows
        .map(
          (r) =>
            `<tr><td>${dstr(r.dt)}</td><td>${r.m.nome}</td><td>${r.m.g}</td><td>${r.h}</td><td>${r.c != null ? fm(r.c) : "–"}</td><td>${tag(r.s)}</td></tr>`,
        )
        .join("")
    : '<tr><td colspan="6" class="empty">Nenhuma ocorrência com esse estado.</td></tr>';
}

function all() {
  renderKPIs();
  renderDrawers();
  renderOcc();
  renderAlerts();
  renderMeds();
  renderHist();
  renderEnv();
}

$("#hoje").textContent = NOW.toLocaleDateString("pt-BR", {
  weekday: "long",
  day: "numeric",
  month: "long",
  year: "numeric",
});
$("#fd").innerHTML = DN.map(
  (d, i) =>
    `<label><input type="checkbox" value="${i}" checked aria-label="${["Domingo", "Segunda", "Terça", "Quarta", "Quinta", "Sexta", "Sábado"][i]}"><span>${d}</span></label>`,
).join("");
document.querySelectorAll("nav button").forEach(
  (b) =>
    (b.onclick = () => {
      document
        .querySelectorAll("nav button")
        .forEach((x) => x.setAttribute("aria-selected", x === b));
      ["hoje", "meds", "hist", "amb"].forEach(
        (t) => ($("#p-" + t).hidden = t !== b.dataset.t),
      );
    }),
);
$("#occ").onclick = (e) => {
  const k = e.target.dataset.k;
  if (k) {
    conf[k] = NM;
    all();
  }
};
$("#mt").onchange = (e) => {
  const m = meds.find((x) => x.id == e.target.dataset.m);
  if (m) {
    m.on = e.target.checked;
    all();
  }
};
$("#hf").onchange = renderHist;
$("#lt").oninput = $("#lu").oninput = renderEnv;
$("#f").onsubmit = (e) => {
  e.preventDefault();
  const d = [...document.querySelectorAll("#fd input:checked")].map(
    (x) => +x.value,
  );
  if (!d.length) {
    alert("Escolha ao menos um dia de uso.");
    return;
  }
  const n = $("#fn").value.trim(),
    g = +$("#fg").value,
    h = $("#fh").value;
  const ex = meds.find(
    (m) => m.nome.toLowerCase() === n.toLowerCase() && m.g === g,
  );
  if (ex) {
    if (!ex.h.includes(h)) ex.h.push(h);
    ex.h.sort();
  } else meds.push({ id: nid++, nome: n, g, h: [h], d, on: true });
  $("#f").reset();
  document.querySelectorAll("#fd input").forEach((x) => (x.checked = true));
  all();
};
$("#demo").onclick = () => {
  if (demoUsed) return;
  demoUsed = true;
  $("#demo").disabled = true;
  meds.push({
    id: nid++,
    nome: "Teste de alarme",
    g: 2,
    h: [fm(NM)],
    d: ALL,
    on: true,
  });
  all();
};
all();
