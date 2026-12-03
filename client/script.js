/*=============================================================
  MedBox IoT – script.js (dashboard conectado ao Firebase)
  Estrutura no banco: MedBox/usuarios/{uid}/
    medicamentos/{id}  { nome, gaveta, horarios[], diasSemana[], ativo }
    historico/{id}     { medicamentoId, nome, gaveta, horarioProgramado,
                         horarioConfirmacao, status }   (gravado pelo ESP32)
    dispositivos/{id}  { online, ultimaAtualizacao, sensores{temperatura, umidade} }
    alertas/{id}       { tipo, mensagem, data, visualizado }
    configuracoes      { tempMax, umidMax }
=============================================================*/

import {
  auth, db, onAuthStateChanged, signOut,
  ref, onValue, push, set, update, remove, query, orderByChild, limitToLast,
} from "../database/firebase.js";

/*------------------ Utilitários ------------------*/

const $ = (s) => document.querySelector(s);
const p = (n) => String(n).padStart(2, "0");
const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
const arr = (v) => (Array.isArray(v) ? v : v && typeof v === "object" ? Object.values(v) : []);
const tm = (h) => +h.slice(0, 2) * 60 + +h.slice(3);
const ymd = (d) => d.getFullYear() * 10000 + (d.getMonth() + 1) * 100 + d.getDate();
const hora = (d) => p(d.getHours()) + ":" + p(d.getMinutes());
const dstr = (d) => d.toLocaleDateString("pt-BR", { weekday: "short", day: "2-digit", month: "2-digit" });
const ha = (s) => (s < 60 ? "agora há pouco" : s < 3600 ? `há ${Math.round(s / 60)} min` : s < 86400 ? `há ${Math.round(s / 3600)} h` : `há ${Math.round(s / 86400)} d`);

const PRAZO = 60;                       // minutos até virar "não confirmado" (igual ao firmware)
const DN = ["D", "S", "T", "Q", "Q", "S", "S"];
const DIAS = ["dom", "seg", "ter", "qua", "qui", "sex", "sáb"];
const LBL = { agendado: "Agendado", pendente: "Pendente", confirmado: "Confirmado", atrasado: "Atrasado", nao_confirmado: "Não confirmado", sem_registro: "Sem registro" };
const tag = (s) => `<span class="tag s-${s}">${LBL[s] || esc(s)}</span>`;

/*------------------ Estado ------------------*/

let base = "", iniciado = false, tCfg;
let meds = [], hist = [], alertas = [], dev = null;
let cfg = { tempMax: 30, umidMax: 70 };
const T = [], U = [];                   // leituras recebidas desde que a página abriu

/*------------------ Leitura dos dados do banco ------------------*/

const lerMeds = (v) => Object.entries(v || {}).map(([id, m]) => ({
  id,
  nome: m.nome || "Sem nome",
  g: Number(m.gaveta) || 0,
  h: arr(m.horarios).filter((x) => /^\d{2}:\d{2}$/.test(x)).sort(),
  d: arr(m.diasSemana).map(Number),
  on: m.ativo !== false,
}));

const lerHist = (v) => Object.entries(v || {}).map(([id, r]) => ({
  id,
  nome: r.nome || "–",
  g: Number(r.gaveta) || 0,
  prog: new Date(r.horarioProgramado),
  conf: r.horarioConfirmacao ? new Date(r.horarioConfirmacao) : null,
  status: r.status || "pendente",
})).filter((r) => !isNaN(r.prog)).sort((a, b) => b.prog - a.prog);

const lerAlertas = (v) => Object.entries(v || {})
  .map(([id, a]) => ({ id, msg: a.mensagem || a.tipo || "Alerta", vis: a.visualizado === true, data: a.data || "" }))
  .filter((a) => !a.vis)
  .sort((a, b) => b.data.localeCompare(a.data));

function lerDisp(v) {
  const e = Object.entries(v || {});
  if (!e.length) return null;
  const [id, d] = e.find(([k]) => k === "medbox01") || e[0];
  return {
    id,
    online: d.online === true,
    ultima: d.ultimaAtualizacao ? new Date(d.ultimaAtualizacao) : null,
    temp: d.sensores?.temperatura != null ? Number(d.sensores.temperatura) : null,
    umid: d.sensores?.umidade != null ? Number(d.sensores.umidade) : null,
  };
}

// Pendente depois do prazo = o ESP32 ainda não atualizou, mas pelo prazo já é "não confirmado"
const efetivo = (r) => (r.status === "pendente" && Date.now() > r.prog.getTime() + (PRAZO + 2) * 60000 ? "nao_confirmado" : r.status);

/*------------------ Doses de hoje ------------------*/

function ocorrenciasHoje() {
  const now = new Date(), hoje = ymd(now), nm = now.getHours() * 60 + now.getMinutes();
  const mapa = Object.fromEntries(hist.map((r) => [r.id, r]));
  return meds.filter((m) => m.on && m.d.includes(now.getDay()))
    .flatMap((m) => m.h.map((h) => {
      const t = tm(h), r = mapa[`${m.id}_${hoje}_${h.replace(":", "")}`];   // mesmo ID que o firmware grava
      return { m, h, t, s: r ? efetivo(r) : nm < t ? "agendado" : "sem_registro", conf: r?.conf };
    }))
    .sort((a, b) => a.t - b.t);
}

/*------------------ Renderização ------------------*/

function renderChip() {
  const dot = $("#devdot"), el = $("#dev");
  if (!dev) { el.textContent = "Nenhuma caixa conectada ainda"; dot.classList.add("off"); return; }
  const idade = dev.ultima ? (Date.now() - dev.ultima.getTime()) / 1000 : Infinity;
  const on = dev.online && idade < 120;
  dot.classList.toggle("off", !on);
  el.textContent = (on ? "Caixa online" : "Caixa offline") + (dev.ultima ? " · última leitura " + ha(idade) : "");
}

function renderKPIs() {
  const lim = Date.now() - 7 * 864e5;
  const r7 = hist.filter((r) => r.prog.getTime() >= lim).map(efetivo).filter((s) => s !== "pendente");
  const ok = r7.filter((s) => s === "confirmado").length;
  const ruim = r7.filter((s) => s === "atrasado" || s === "nao_confirmado").length;
  const rest = ocorrenciasHoje().filter((o) => o.s === "agendado" || o.s === "pendente").length;
  const amb = dev && dev.temp != null ? `${dev.temp.toFixed(1)} °C · ${Math.round(dev.umid)}%` : "–";
  const k = [
    [r7.length ? Math.round((ok / r7.length) * 100) + "%" : "–", "Confirmadas no prazo (7 dias)"],
    [rest, "Doses restantes hoje"],
    [ruim, "Atrasadas ou não confirmadas (7 dias)"],
    [amb, "Temperatura e umidade agora"],
  ];
  $("#kpis").innerHTML = k.map(([v, l]) => `<div class="kpi"><b>${v}</b><span>${l}</span></div>`).join("");
}

function renderGavetas() {
  const occ = ocorrenciasHoje(), pend = hist.filter((r) => efetivo(r) === "pendente");
  $("#drawers").innerHTML = [1, 2, 3, 4].map((g) => {
    const act = pend.find((r) => r.g === g);
    const nx = occ.find((o) => o.m.g === g && o.s === "agendado");
    const ms = [...new Set(meds.filter((m) => m.g === g && m.on).map((m) => m.nome))].join(", ") || "Vazia";
    const info = act ? `Alerta agora desde ${hora(act.prog)}` : nx ? `Próxima dose às ${nx.h}` : occ.some((o) => o.m.g === g) ? "Sem mais doses hoje" : "Sem doses hoje";
    return `<div class="drawer${act ? " alert" : ""}" style="--c:var(--drawer-${g})"><h3>Gaveta ${g}<span class="led" title="${act ? "LED piscando" : "LED apagado"}"></span></h3><div class="med">${esc(ms)}</div><div class="nx">${info}</div></div>`;
  }).join("");
}

function renderOcc() {
  const O = ocorrenciasHoje();
  $("#occ").innerHTML = O.length ? O.map((o) =>
    `<div class="row"><span class="t">${o.h}</span><span class="m">${esc(o.m.nome)}<small>Gaveta ${o.m.g}${o.conf ? " · confirmado às " + hora(o.conf) : ""}</small></span>${tag(o.s)}</div>`
  ).join("") : '<p class="empty">Nenhuma dose programada para hoje.</p>';
}

function renderAlerts() {
  const a = alertas.map((x) => `<div class="row"><span class="tag s-nao_confirmado">Atenção</span><span class="m">${esc(x.msg)}</span><button class="btn btn--alt" data-a="${esc(x.id)}">Visto</button></div>`);
  const amb = (m) => `<div class="row"><span class="tag s-nao_confirmado">Atenção</span><span class="m">${m}</span></div>`;
  if (dev?.temp != null && dev.temp > cfg.tempMax) a.push(amb("Temperatura interna acima do limite."));
  if (dev?.umid != null && dev.umid > cfg.umidMax) a.push(amb("Umidade interna acima do limite."));
  $("#alerts").innerHTML = a.length ? a.join("") : '<p class="empty">Nenhum alerta. Tudo certo por enquanto.</p>';
}

function renderMeds() {
  $("#mt").innerHTML = meds.length ? meds.map((m) =>
    `<tr><td>${esc(m.nome)}</td><td><span class="tag" style="color:var(--drawer-${m.g})">Gaveta ${m.g}</span></td><td>${m.h.join(", ") || "–"}</td><td>${m.d.length === 7 ? "Todos os dias" : m.d.map((d) => DIAS[d]).join(", ")}</td><td><input type="checkbox" data-m="${esc(m.id)}" ${m.on ? "checked" : ""} aria-label="Ativar ${esc(m.nome)}"></td><td><button type="button" class="btn-link" data-del="${esc(m.id)}">Excluir</button></td></tr>`
  ).join("") : '<tr><td colspan="6" class="empty">Nenhum medicamento cadastrado ainda.</td></tr>';
}

function renderHist() {
  const f = $("#hf").value;
  const rows = hist.map((r) => ({ ...r, s: efetivo(r) })).filter((r) => !f || r.s === f).slice(0, 100);
  $("#ht").innerHTML = rows.length ? rows.map((r) =>
    `<tr><td>${dstr(r.prog)}</td><td>${esc(r.nome)}</td><td>${r.g}</td><td>${hora(r.prog)}</td><td>${r.conf ? hora(r.conf) : "–"}</td><td>${tag(r.s)}</td></tr>`
  ).join("") : '<tr><td colspan="6" class="empty">Nenhuma ocorrência registrada.</td></tr>';
}

function spark(a, c) {
  if (a.length < 2) return '<p class="sub">O gráfico aparece a partir da segunda leitura.</p>';
  const mn = Math.min(...a), mx = Math.max(...a), r = mx - mn || 1;
  const pts = a.map((v, i) => `${((i / (a.length - 1)) * 300).toFixed(1)},${(70 - ((v - mn) / r) * 60).toFixed(1)}`).join(" ");
  return `<svg class="sp" viewBox="0 0 300 75" preserveAspectRatio="none" role="img" aria-label="Leituras recentes"><polyline points="${pts}" fill="none" stroke="${c}" stroke-width="2.5" vector-effect="non-scaling-stroke"/></svg>`;
}

function renderEnv() {
  if (!dev || dev.temp == null) {
    $("#env").innerHTML = '<div class="panel"><h2>Ambiente</h2><p class="empty">Aguardando a primeira leitura da caixa.</p></div>';
    return;
  }
  const lim = (v, l) => (v > l ? '<span class="tag s-nao_confirmado">Acima do limite</span>' : '<span class="tag s-confirmado">Dentro do limite</span>');
  const mm = (a) => `mín ${Math.min(...a).toFixed(1)} · máx ${Math.max(...a).toFixed(1)}`;
  $("#env").innerHTML =
    `<div class="panel"><h2>Temperatura interna</h2><div class="big">${dev.temp.toFixed(1)} °C</div><p class="sub">${lim(dev.temp, cfg.tempMax)} · ${mm(T)}</p>${spark(T, "var(--drawer-1)")}<small class="sub">Leituras desde que a página foi aberta</small></div>` +
    `<div class="panel"><h2>Umidade interna</h2><div class="big">${Math.round(dev.umid)} %</div><p class="sub">${lim(dev.umid, cfg.umidMax)} · ${mm(U)}</p>${spark(U, "var(--drawer-2)")}<small class="sub">Leituras desde que a página foi aberta</small></div>`;
}

function renderTudo() {
  renderChip(); renderKPIs(); renderGavetas(); renderOcc(); renderAlerts(); renderMeds(); renderHist(); renderEnv();
}

/*------------------ Ligação com o Firebase ------------------*/

function erroDb(e) {
  console.error(e);
  $("#dev").textContent = "Erro ao ler o banco: " + (e.code || e.message);
}

function iniciar() {
  const r = (path) => ref(db, `${base}/${path}`);
  const L = (q, cb) => onValue(q, (s) => cb(s.val()), erroDb);

  L(r("medicamentos"), (v) => { meds = lerMeds(v); renderTudo(); });
  L(query(r("historico"), orderByChild("horarioProgramado"), limitToLast(300)), (v) => { hist = lerHist(v); renderTudo(); });
  L(query(r("alertas"), orderByChild("data"), limitToLast(30)), (v) => { alertas = lerAlertas(v); renderAlerts(); });
  L(r("dispositivos"), (v) => {
    const novo = lerDisp(v);
    if (novo && novo.temp != null && (!dev || String(novo.ultima) !== String(dev.ultima))) {
      T.push(novo.temp); U.push(novo.umid);
      if (T.length > 60) { T.shift(); U.shift(); }
    }
    dev = novo;
    renderChip(); renderKPIs(); renderAlerts(); renderEnv();
  });
  L(r("configuracoes"), (v) => {
    if (v) {
      cfg = { tempMax: Number(v.tempMax) || 30, umidMax: Number(v.umidMax) || 70 };
      if (document.activeElement?.id !== "lt") $("#lt").value = cfg.tempMax;
      if (document.activeElement?.id !== "lu") $("#lu").value = cfg.umidMax;
    }
    renderAlerts(); renderEnv();
  });
  setInterval(renderTudo, 30000);       // atualiza horários e "há X min"
}

onAuthStateChanged(auth, (user) => {
  if (!user) { location.replace("login.html"); return; }
  base = `MedBox/usuarios/${user.uid}`;
  $("#usr").textContent = user.email;
  $("#uid").textContent = user.uid;
  update(ref(db, base), { email: user.email }).catch(erroDb);
  if (!iniciado) { iniciado = true; iniciar(); }
});

/*------------------ Interações ------------------*/

$("#hoje").textContent = new Date().toLocaleDateString("pt-BR", { weekday: "long", day: "numeric", month: "long", year: "numeric" });
$("#fd").innerHTML = DN.map((d, i) => `<label><input type="checkbox" value="${i}" checked aria-label="${["Domingo", "Segunda", "Terça", "Quarta", "Quinta", "Sexta", "Sábado"][i]}"><span>${d}</span></label>`).join("");

document.querySelectorAll("nav button").forEach((b) => (b.onclick = () => {
  document.querySelectorAll("nav button").forEach((x) => x.setAttribute("aria-selected", x === b));
  ["hoje", "meds", "hist", "amb"].forEach((t) => ($("#p-" + t).hidden = t !== b.dataset.t));
}));

$("#sair").onclick = async () => { await signOut(auth); location.replace("login.html"); };
$("#hf").onchange = renderHist;

$("#alerts").onclick = (e) => {
  const id = e.target.dataset.a;
  if (id) update(ref(db, `${base}/alertas/${id}`), { visualizado: true }).catch(erroDb);
};

$("#mt").onchange = (e) => {
  const id = e.target.dataset.m;
  if (id) update(ref(db, `${base}/medicamentos/${id}`), { ativo: e.target.checked }).catch(erroDb);
};

$("#mt").onclick = (e) => {
  const id = e.target.dataset.del, m = meds.find((x) => x.id === id);
  if (m && confirm(`Excluir ${m.nome}? O histórico já registrado continua guardado.`)) remove(ref(db, `${base}/medicamentos/${id}`)).catch(erroDb);
};

$("#f").onsubmit = async (e) => {
  e.preventDefault();
  const dias = [...document.querySelectorAll("#fd input:checked")].map((x) => +x.value);
  if (!dias.length) { alert("Escolha ao menos um dia de uso."); return; }
  const nome = $("#fn").value.trim(), g = +$("#fg").value, h = $("#fh").value;
  const ex = meds.find((m) => m.nome.toLowerCase() === nome.toLowerCase() && m.g === g);
  try {
    if (ex) {
      if (ex.h.includes(h)) { alert("Esse horário já está cadastrado."); return; }
      if (ex.h.length >= 4) { alert("Cada medicamento aceita até 4 horários."); return; }
      await update(ref(db, `${base}/medicamentos/${ex.id}`), { horarios: [...ex.h, h].sort() });
    } else {
      if (meds.length >= 12) { alert("A caixa aceita até 12 medicamentos cadastrados."); return; }
      await set(push(ref(db, `${base}/medicamentos`)), { nome, gaveta: g, horarios: [h], diasSemana: dias, ativo: true });
    }
    $("#f").reset();
    document.querySelectorAll("#fd input").forEach((x) => (x.checked = true));
  } catch (err) { erroDb(err); }
};

$("#lt").oninput = $("#lu").oninput = () => {
  cfg = { tempMax: +$("#lt").value || 30, umidMax: +$("#lu").value || 70 };
  renderAlerts(); renderEnv();
  clearTimeout(tCfg);
  tCfg = setTimeout(() => update(ref(db, `${base}/configuracoes`), cfg).catch(erroDb), 600);
};
