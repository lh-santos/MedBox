/*=============================================================
  MedBox IoT - Dashboard conectado ao Firebase

  Estrutura:
  MedBox/usuarios/{uid}/
    medicamentos/{id}
    historico/{id}
    dispositivos/{id}
    gavetas/{1..4}
    alertas/{id}
    configuracoes
=============================================================*/

import {
  auth, db, onAuthStateChanged, signOut,
  ref, onValue, push, set, update, remove,
  query, orderByChild, limitToLast,
} from "../database/firebase.js";

/*------------------ UTILITÁRIOS ------------------*/

const $ = (s) => document.querySelector(s);

const p = (n) => String(n).padStart(2, "0");

const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({
  "&": "&amp;",
  "<": "&lt;",
  ">": "&gt;",
  '"': "&quot;",
  "'": "&#39;",
}[c]));

const arr = (v) => (
  Array.isArray(v)
    ? v
    : v && typeof v === "object"
      ? Object.values(v)
      : []
);

const tm = (h) => +h.slice(0, 2) * 60 + +h.slice(3);

const ymd = (d) =>
  d.getFullYear() * 10000 +
  (d.getMonth() + 1) * 100 +
  d.getDate();

const hora = (d) => p(d.getHours()) + ":" + p(d.getMinutes());

const dstr = (d) => d.toLocaleDateString("pt-BR", {
  weekday: "short",
  day: "2-digit",
  month: "2-digit",
});

const ha = (s) => (
  s < 60 ? "agora há pouco" :
  s < 3600 ? `há ${Math.round(s / 60)} min` :
  s < 86400 ? `há ${Math.round(s / 3600)} h` :
  `há ${Math.round(s / 86400)} d`
);

function dataValida(valor) {
  if (valor == null || valor === "") return null;

  const d = new Date(valor);

  return Number.isNaN(d.getTime()) ? null : d;
}

function numeroValido(valor) {
  if (valor === null || valor === undefined || valor === "") {
    return null;
  }

  const n = Number(valor);

  return Number.isFinite(n) ? n : null;
}

/*------------------ CONFIGURAÇÕES ------------------*/

const PRAZO = 60;

const DN = ["D", "S", "T", "Q", "Q", "S", "S"];

const DIAS = [
  "dom", "seg", "ter", "qua",
  "qui", "sex", "sáb"
];

const LBL = {
  agendado: "Agendado",
  pendente: "Pendente",
  confirmado: "Confirmado",
  atrasado: "Atrasado",
  nao_confirmado: "Não confirmado",
  sem_registro: "Sem registro",
};

const tag = (s) =>
  `<span class="tag s-${esc(s)}">${LBL[s] || esc(s)}</span>`;

/*------------------ ESTADO DO SISTEMA ------------------*/

let base = "";
let iniciado = false;
let tCfg;

let meds = [];
let hist = [];
let alertas = [];
let dev = null;
let gavetas = {};

let cfg = {
  tempMax: 30,
  umidMax: 70,
};

const T = [];
const U = [];

/*------------------ GAVETAS PADRÃO ------------------*/

const GAVETAS_PADRAO = {
  1: {
    ativa: true,
    modo: "funcional",
    hardwareConectado: false,
    servo: {
      status: "aguardando_integracao"
    },
    balanca: {
      status: "aguardando_integracao"
    },
  },

  2: {
    ativa: false,
    modo: "simulada",
    hardwareConectado: false,
  },

  3: {
    ativa: false,
    modo: "simulada",
    hardwareConectado: false,
  },

  4: {
    ativa: false,
    modo: "simulada",
    hardwareConectado: false,
  },
};

/*------------------ LEITURA DO FIREBASE ------------------*/

function lerMeds(v) {
  return Object.entries(v || {}).map(([id, m]) => {
    const pesoUnitario = Number(m.pesoUnitario) || 0;
    const quantidadeInicial = Number(m.quantidadeInicial) || 0;
    const quantidadeAtual = Number(
      m.quantidadeAtual ?? quantidadeInicial
    );

    const pesoRestante = Number(
      m.pesoRestante ?? (pesoUnitario * quantidadeAtual)
    );

    return {
      id,
      nome: m.nome || "Sem nome",
      g: Number(m.gaveta) || 0,

      h: arr(m.horarios)
        .filter((x) => /^\d{2}:\d{2}$/.test(x))
        .sort(),

      d: arr(m.diasSemana)
        .map(Number)
        .filter((d) => d >= 0 && d <= 6),

      on: m.ativo !== false,

      pesoUnitario,
      quantidadeInicial,
      quantidadeAtual,
      pesoRestante,
    };
  });
}

function lerHist(v) {
  return Object.entries(v || {}).map(([id, r]) => {
    const prog = dataValida(r.horarioProgramado);

    return {
      id,
      nome: r.nome || "–",
      g: Number(r.gaveta) || 0,
      prog,
      conf: dataValida(r.horarioConfirmacao),
      status: r.status || "pendente",
    };
  })
  .filter((r) => r.prog)
  .sort((a, b) => b.prog - a.prog);
}

function lerAlertas(v) {
  return Object.entries(v || {})
    .map(([id, a]) => ({
      id,
      msg: a.mensagem || a.tipo || "Alerta",
      vis: a.visualizado === true,
      data: a.data || "",
    }))
    .filter((a) => !a.vis)
    .sort((a, b) =>
      String(b.data).localeCompare(String(a.data))
    );
}

function lerDisp(v) {
  const e = Object.entries(v || {});

  if (!e.length) return null;

  const [id, d] =
    e.find(([k]) => k === "medbox01") || e[0];

  const sensores = d.sensores || {};

  const sensorDisponivel = sensores.disponivel !== false;

  const temp = sensorDisponivel
    ? numeroValido(sensores.temperatura)
    : null;

  const umid = sensorDisponivel
    ? numeroValido(sensores.umidade)
    : null;

  return {
    id,
    online: d.online === true,
    ultima: dataValida(d.ultimaAtualizacao),
    temp,
    umid,
    sensorDisponivel: sensores.disponivel === true,
    status: d.status || "aguardando_conexao",
  };
}

function lerGavetas(v) {
  const resultado = {};

  for (let n = 1; n <= 4; n++) {
    const recebida = v?.[String(n)] || {};
    const padrao = GAVETAS_PADRAO[n];

    resultado[n] = {
      ...padrao,
      ...recebida,

      servo: {
        ...(padrao.servo || {}),
        ...(recebida.servo || {}),
      },

      balanca: {
        ...(padrao.balanca || {}),
        ...(recebida.balanca || {}),
      },
    };
  }

  return resultado;
}

/*------------------ STATUS DAS DOSES ------------------*/

const efetivo = (r) => (
  r.status === "pendente" &&
  Date.now() >
    r.prog.getTime() + (PRAZO + 2) * 60000
      ? "nao_confirmado"
      : r.status
);

/*------------------ DOSES DE HOJE ------------------*/

function ocorrenciasHoje() {
  const now = new Date();

  const hoje = ymd(now);

  const nm = now.getHours() * 60 + now.getMinutes();

  const mapa = Object.fromEntries(
    hist.map((r) => [r.id, r])
  );

  return meds
    .filter((m) => m.on && m.d.includes(now.getDay()))

    .flatMap((m) => m.h.map((h) => {
      const id =
        `${m.id}_${hoje}_${h.replace(":", "")}`;

      const r = mapa[id];

      const t = tm(h);

      return {
        m,
        h,
        t,

        s: r
          ? efetivo(r)
          : nm < t
            ? "agendado"
            : "sem_registro",

        conf: r?.conf,
      };
    }))

    .sort((a, b) => a.t - b.t);
}

/*------------------ INDICADOR DO DISPOSITIVO ------------------*/

function renderChip() {
  const dot = $("#devdot");
  const el = $("#dev");

  if (!dev) {
    el.textContent = "Nenhuma caixa cadastrada";
    dot.classList.add("off");
    return;
  }

  const idade = dev.ultima
    ? (Date.now() - dev.ultima.getTime()) / 1000
    : Infinity;

  const recente = idade < 120;

  const online = dev.online && (!dev.ultima || recente);

  dot.classList.toggle("off", !online);

  el.textContent =
    (online ? "Caixa online" : "Caixa offline") +
    (dev.ultima
      ? " · última atualização " + ha(Math.max(0, idade))
      : "");
}

/*------------------ INDICADORES PRINCIPAIS ------------------*/

function renderKPIs() {
  const limite = Date.now() - 7 * 864e5;

  const r7 = hist
    .filter((r) => r.prog.getTime() >= limite)
    .map(efetivo)
    .filter((s) => s !== "pendente");

  const ok = r7.filter(
    (s) => s === "confirmado"
  ).length;

  const ruim = r7.filter(
    (s) => s === "atrasado" || s === "nao_confirmado"
  ).length;

  const restantes = ocorrenciasHoje()
    .filter((o) =>
      o.s === "agendado" || o.s === "pendente"
    ).length;

  let ambiente = "Aguardando sensores";

  if (dev && (dev.temp != null || dev.umid != null)) {
    const partes = [];

    if (dev.temp != null) {
      partes.push(`${dev.temp.toFixed(1)} °C`);
    }

    if (dev.umid != null) {
      partes.push(`${Math.round(dev.umid)}%`);
    }

    ambiente = partes.join(" · ");
  }

  const k = [
    [
      r7.length
        ? Math.round((ok / r7.length) * 100) + "%"
        : "–",
      "Confirmadas no prazo (7 dias)",
    ],

    [restantes, "Doses restantes hoje"],

    [ruim, "Atrasadas ou não confirmadas (7 dias)"],

    [ambiente, "Temperatura e umidade agora"],
  ];

  $("#kpis").innerHTML = k.map(([v, l]) =>
    `<div class="kpi">
      <b>${esc(v)}</b>
      <span>${esc(l)}</span>
    </div>`
  ).join("");
}

/*------------------ RENDERIZAÇÃO DAS GAVETAS ------------------*/

function statusGaveta(dados) {
  if (
    dados.modo === "simulada" ||
    dados.ativa === false
  ) {
    return '<span class="tag">Simulada</span>';
  }

  if (dados.hardwareConectado === true) {
    return '<span class="tag s-confirmado">Hardware conectado</span>';
  }

  return '<span class="tag">Aguardando hardware</span>';
}

function renderGavetas() {
  const occ = ocorrenciasHoje();

  const pendentes = hist.filter(
    (r) => efetivo(r) === "pendente"
  );

  $("#drawers").innerHTML = [1, 2, 3, 4].map((g) => {
    const dados =
      gavetas[g] || GAVETAS_PADRAO[g];

    const funcional =
      dados.ativa !== false &&
      dados.modo !== "simulada";

    const alerta = funcional
      ? pendentes.find((r) => r.g === g)
      : null;

    const proxima = funcional
      ? occ.find((o) =>
          o.m.g === g && o.s === "agendado"
        )
      : null;

    const nomes = funcional
      ? [
          ...new Set(
            meds
              .filter((m) => m.g === g && m.on)
              .map((m) => m.nome)
          ),
        ].join(", ") || "Vazia"
      : "Uso demonstrativo";

    let info = "Gaveta simulada — sem acionamento físico";

    if (funcional) {
      info = alerta
        ? `Dose pendente desde ${hora(alerta.prog)}`
        : proxima
          ? `Próxima dose às ${proxima.h}`
          : occ.some((o) => o.m.g === g)
            ? "Sem mais doses hoje"
            : "Sem doses hoje";
    }

    let componentes = "";

    if (g === 1) {
      const servo =
        dados.servo?.status || "aguardando_integracao";

      const balanca =
        dados.balanca?.status || "aguardando_integracao";

      componentes = `
        <div class="drawer-components">
          <small>Servo: ${esc(servo.replaceAll("_", " "))}</small>
          <small>Balança: ${esc(balanca.replaceAll("_", " "))}</small>
        </div>
      `;
    }

    return `
      <div class="drawer${alerta ? " alert" : ""}"
           style="--c:var(--drawer-${g})">

        <h3>
          Gaveta ${g}
          <span class="led"
                title="${alerta ? "Dose pendente" : "Sem alerta"}">
          </span>
        </h3>

        <div class="med">${esc(nomes)}</div>

        <div class="nx">${esc(info)}</div>

        <div class="drawer-state">
          ${statusGaveta(dados)}
        </div>

        ${componentes}

      </div>
    `;
  }).join("");
}

/*------------------ DOSES DO DIA ------------------*/

function renderOcc() {
  const ocorrencias = ocorrenciasHoje();

  $("#occ").innerHTML = ocorrencias.length
    ? ocorrencias.map((o) => `
        <div class="row">
          <span class="t">${esc(o.h)}</span>

          <span class="m">
            ${esc(o.m.nome)}
            <small>
              Gaveta ${o.m.g}
              ${o.conf
                ? " · confirmado às " + hora(o.conf)
                : ""}
            </small>
          </span>

          ${tag(o.s)}
        </div>
      `).join("")
    : '<p class="empty">Nenhuma dose programada para hoje.</p>';
}

/*------------------ ALERTAS ------------------*/

function renderAlerts() {
  const lista = alertas.map((x) => `
    <div class="row">
      <span class="tag s-nao_confirmado">Atenção</span>

      <span class="m">${esc(x.msg)}</span>

      <button
        class="btn btn--alt"
        data-a="${esc(x.id)}"
        type="button">
        Visto
      </button>
    </div>
  `);

  if (dev?.temp != null && dev.temp > cfg.tempMax) {
    lista.push(`
      <div class="row">
        <span class="tag s-nao_confirmado">Atenção</span>
        <span class="m">Temperatura interna acima do limite.</span>
      </div>
    `);
  }

  if (dev?.umid != null && dev.umid > cfg.umidMax) {
    lista.push(`
      <div class="row">
        <span class="tag s-nao_confirmado">Atenção</span>
        <span class="m">Umidade interna acima do limite.</span>
      </div>
    `);
  }

  $("#alerts").innerHTML = lista.length
    ? lista.join("")
    : '<p class="empty">Nenhum alerta. Tudo certo por enquanto.</p>';
}

/*------------------ TABELA DE MEDICAMENTOS ------------------*/

function renderMeds() {
  $("#mt").innerHTML = meds.length
    ? meds.map((m) => `
      <tr>
        <td>${esc(m.nome)}</td>

        <td>
          <span class="tag" style="color:var(--drawer-${m.g})">
            Gaveta ${m.g}
          </span>
        </td>

        <td>${esc(m.h.join(", ") || "–")}</td>

        <td>
          ${m.d.length === 7
            ? "Todos os dias"
            : esc(m.d.map((d) => DIAS[d]).join(", "))}
        </td>

        <td>
          ${m.quantidadeAtual} / ${m.quantidadeInicial}
          <small>comprimidos</small>
        </td>

        <td>
          ${m.pesoRestante.toFixed(3)} g
          <small>${m.pesoUnitario.toFixed(3)} g por comprimido</small>
        </td>

        <td>
          <input
            type="checkbox"
            data-m="${esc(m.id)}"
            ${m.on ? "checked" : ""}
            aria-label="Ativar ${esc(m.nome)}"
          >
        </td>

        <td>
          <button
            type="button"
            class="btn-link"
            data-del="${esc(m.id)}">
            Excluir
          </button>
        </td>
      </tr>
    `).join("")
    : `
      <tr>
        <td colspan="8" class="empty">
          Nenhum medicamento cadastrado ainda.
        </td>
      </tr>
    `;
}

/*------------------ HISTÓRICO ------------------*/

function renderHist() {
  const filtro = $("#hf").value;

  const linhas = hist
    .map((r) => ({ ...r, s: efetivo(r) }))
    .filter((r) => !filtro || r.s === filtro)
    .slice(0, 100);

  $("#ht").innerHTML = linhas.length
    ? linhas.map((r) => `
      <tr>
        <td>${esc(dstr(r.prog))}</td>
        <td>${esc(r.nome)}</td>
        <td>${r.g || "–"}</td>
        <td>${esc(hora(r.prog))}</td>
        <td>${r.conf ? esc(hora(r.conf)) : "–"}</td>
        <td>${tag(r.s)}</td>
      </tr>
    `).join("")
    : `
      <tr>
        <td colspan="6" class="empty">
          Nenhuma ocorrência registrada.
        </td>
      </tr>
    `;
}

/*------------------ GRÁFICOS AMBIENTAIS ------------------*/

function spark(valores, cor) {
  if (valores.length < 2) {
    return `
      <p class="sub">
        O gráfico aparecerá após receber pelo menos duas leituras reais.
      </p>
    `;
  }

  const minimo = Math.min(...valores);
  const maximo = Math.max(...valores);
  const faixa = maximo - minimo || 1;

  const pontos = valores.map((valor, i) =>
    `${(
      (i / (valores.length - 1)) * 300
    ).toFixed(1)},${(
      70 - ((valor - minimo) / faixa) * 60
    ).toFixed(1)}`
  ).join(" ");

  return `
    <svg
      class="sp"
      viewBox="0 0 300 75"
      preserveAspectRatio="none"
      role="img"
      aria-label="Leituras recentes">

      <polyline
        points="${pontos}"
        fill="none"
        stroke="${cor}"
        stroke-width="2.5"
        vector-effect="non-scaling-stroke">
      </polyline>

    </svg>
  `;
}

function renderEnv() {
  const temperatura = dev?.temp;
  const umidade = dev?.umid;

  const painel = (
    titulo,
    valor,
    unidade,
    limite,
    leituras,
    cor
  ) => {
    if (valor == null) {
      return `
        <div class="panel">
          <h2>${titulo}</h2>
          <div class="big">—</div>
          <p class="empty">
            Aguardando leitura real do sensor.
          </p>
        </div>
      `;
    }

    const situacao = valor > limite
      ? '<span class="tag s-nao_confirmado">Acima do limite</span>'
      : '<span class="tag s-confirmado">Dentro do limite</span>';

    const minMax = leituras.length
      ? `
        <p class="sub">
          Mín. ${Math.min(...leituras).toFixed(1)}
          · Máx. ${Math.max(...leituras).toFixed(1)}
        </p>
      `
      : "";

    return `
      <div class="panel">
        <h2>${titulo}</h2>

        <div class="big">
          ${valor.toFixed(1)} ${unidade}
        </div>

        <p class="sub">
          ${situacao} · Limite: ${limite} ${unidade}
        </p>

        ${minMax}

        ${spark(leituras, cor)}

        <small class="sub">
          Leituras reais recebidas desde que a página foi aberta
        </small>
      </div>
    `;
  };

  $("#env").innerHTML =
    painel(
      "Temperatura interna",
      temperatura,
      "°C",
      cfg.tempMax,
      T,
      "var(--drawer-1)"
    ) +
    painel(
      "Umidade interna",
      umidade,
      "%",
      cfg.umidMax,
      U,
      "var(--drawer-2)"
    );
}

/*------------------ ATUALIZAR TELA ------------------*/

function renderTudo() {
  renderChip();
  renderKPIs();
  renderGavetas();
  renderOcc();
  renderAlerts();
  renderMeds();
  renderHist();
  renderEnv();
}

/*------------------ ERROS DO FIREBASE ------------------*/

function erroDb(e) {
  console.error("Erro no Firebase:", e);

  const el = $("#dev");

  if (el) {
    el.textContent =
      "Erro ao acessar o banco: " + (e.code || e.message);
  }
}

/*------------------ OPÇÕES DAS GAVETAS ------------------*/

function atualizarOpcoesGaveta() {
  const select = $("#fg");

  if (!select) return;

  [...select.options].forEach((opcao) => {
    const numero = Number(opcao.value || opcao.textContent);

    opcao.value = String(numero);

    const dados =
      gavetas[numero] || GAVETAS_PADRAO[numero];

    const disponivel =
      dados &&
      dados.ativa !== false &&
      dados.modo !== "simulada";

    opcao.disabled = !disponivel;

    opcao.textContent =
      `Gaveta ${numero}` +
      (disponivel ? " — funcional" : " — simulada");
  });

  select.value = "1";
}

/*------------------ CONEXÃO COM O FIREBASE ------------------*/

function iniciar() {
  const caminho = (path) =>
    ref(db, `${base}/${path}`);

  const ouvir = (consulta, callback) =>
    onValue(
      consulta,
      (snapshot) => callback(snapshot.val()),
      erroDb
    );

  // Medicamentos
  ouvir(caminho("medicamentos"), (v) => {
    meds = lerMeds(v);
    renderTudo();
  });

  // Histórico
  ouvir(
    query(
      caminho("historico"),
      orderByChild("horarioProgramado"),
      limitToLast(300)
    ),
    (v) => {
      hist = lerHist(v);
      renderTudo();
    }
  );

  // Alertas
  ouvir(
    query(
      caminho("alertas"),
      orderByChild("data"),
      limitToLast(30)
    ),
    (v) => {
      alertas = lerAlertas(v);
      renderAlerts();
    }
  );

  // Dispositivo e sensores
  ouvir(caminho("dispositivos"), (v) => {
    const novo = lerDisp(v);

    if (novo) {
      const mudouLeitura =
        !dev ||
        String(novo.ultima) !== String(dev.ultima) ||
        novo.temp !== dev.temp ||
        novo.umid !== dev.umid;

      if (mudouLeitura) {
        if (novo.temp != null) {
          T.push(novo.temp);

          if (T.length > 60) T.shift();
        }

        if (novo.umid != null) {
          U.push(novo.umid);

          if (U.length > 60) U.shift();
        }
      }
    }

    dev = novo;

    renderChip();
    renderKPIs();
    renderAlerts();
    renderEnv();
  });

  // Gavetas
  ouvir(caminho("gavetas"), (v) => {
    gavetas = lerGavetas(v);

    atualizarOpcoesGaveta();
    renderGavetas();
  });

  // Configurações
  ouvir(caminho("configuracoes"), (v) => {
    if (v) {
      const tempMax = numeroValido(v.tempMax);
      const umidMax = numeroValido(v.umidMax);

      cfg = {
        tempMax: tempMax ?? 30,
        umidMax: umidMax ?? 70,
      };

      if (document.activeElement?.id !== "lt") {
        $("#lt").value = cfg.tempMax;
      }

      if (document.activeElement?.id !== "lu") {
        $("#lu").value = cfg.umidMax;
      }
    }

    renderAlerts();
    renderEnv();
  });

  // Atualização dos horários
  setInterval(renderTudo, 30000);
}

/*------------------ AUTENTICAÇÃO ------------------*/

onAuthStateChanged(auth, (user) => {
  if (!user) {
    location.replace("login.html");
    return;
  }

  base = `MedBox/usuarios/${user.uid}`;

  $("#usr").textContent = user.email || "Usuário";
  $("#uid").textContent = user.uid;

  update(ref(db, base), {
    email: user.email || "",
  }).catch(erroDb);

  if (!iniciado) {
    iniciado = true;
    iniciar();
  }
});

/*------------------ INTERAÇÕES DA TELA ------------------*/

// Data atual
$("#hoje").textContent = new Date().toLocaleDateString(
  "pt-BR",
  {
    weekday: "long",
    day: "numeric",
    month: "long",
    year: "numeric",
  }
);

// Dias da semana
$("#fd").innerHTML = DN.map((dia, i) => `
  <label>
    <input
      type="checkbox"
      value="${i}"
      checked
      aria-label="${[
        "Domingo",
        "Segunda",
        "Terça",
        "Quarta",
        "Quinta",
        "Sexta",
        "Sábado",
      ][i]}"
    >
    <span>${dia}</span>
  </label>
`).join("");

// Navegação
document.querySelectorAll("nav button").forEach((botao) => {
  botao.onclick = () => {
    document.querySelectorAll("nav button").forEach((item) => {
      item.setAttribute(
        "aria-selected",
        item === botao ? "true" : "false"
      );
    });

    ["hoje", "meds", "hist", "amb"].forEach((aba) => {
      $("#p-" + aba).hidden =
        aba !== botao.dataset.t;
    });
  };
});

// Sair
$("#sair").onclick = async () => {
  try {
    await signOut(auth);
    location.replace("login.html");
  } catch (e) {
    erroDb(e);
  }
};

// Filtro do histórico
$("#hf").onchange = renderHist;

// Marcar alerta como visto
$("#alerts").onclick = (e) => {
  const id = e.target.dataset.a;

  if (id) {
    update(
      ref(db, `${base}/alertas/${id}`),
      { visualizado: true }
    ).catch(erroDb);
  }
};

// Ativar ou desativar medicamento
$("#mt").onchange = (e) => {
  const id = e.target.dataset.m;

  if (id) {
    update(
      ref(db, `${base}/medicamentos/${id}`),
      { ativo: e.target.checked }
    ).catch(erroDb);
  }
};

// Excluir medicamento
$("#mt").onclick = (e) => {
  const id = e.target.dataset.del;

  const medicamento = meds.find(
    (m) => m.id === id
  );

  if (
    medicamento &&
    confirm(
      `Excluir ${medicamento.nome}? ` +
      "O histórico já registrado continuará guardado."
    )
  ) {
    remove(
      ref(db, `${base}/medicamentos/${id}`)
    ).catch(erroDb);
  }
};

/*------------------ CADASTRO DE MEDICAMENTOS ------------------*/

$("#f").onsubmit = async (e) => {
  e.preventDefault();

  const dias = [
    ...document.querySelectorAll("#fd input:checked")
  ].map((x) => Number(x.value));

  if (!dias.length) {
    alert("Escolha ao menos um dia de uso.");
    return;
  }

  const nome = $("#fn").value.trim();
  const gaveta = Number($("#fg").value);
  const horario = $("#fh").value;

  const pesoUnitario = Number($("#fw").value);
  const quantidadeInicial = Number($("#fq").value);

  const dadosGaveta =
    gavetas[gaveta] || GAVETAS_PADRAO[gaveta];

  if (
    !dadosGaveta ||
    dadosGaveta.ativa === false ||
    dadosGaveta.modo === "simulada"
  ) {
    alert(
      "Essa gaveta é simulada. " +
      "Na apresentação, somente a gaveta 1 está habilitada."
    );
    return;
  }

  if (!nome || !/^\d{2}:\d{2}$/.test(horario)) {
    alert("Preencha o nome e escolha um horário válido.");
    return;
  }

  if (
    !Number.isFinite(pesoUnitario) ||
    pesoUnitario <= 0 ||
    !Number.isInteger(quantidadeInicial) ||
    quantidadeInicial <= 0
  ) {
    alert(
      "Informe um peso válido e uma quantidade inicial inteira maior que zero."
    );
    return;
  }

  const existente = meds.find(
    (m) =>
      m.nome.toLowerCase() === nome.toLowerCase() &&
      m.g === gaveta
  );

  try {
    if (existente) {
      if (existente.h.includes(horario)) {
        alert("Esse horário já está cadastrado.");
        return;
      }

      if (existente.h.length >= 4) {
        alert("Cada medicamento aceita até 4 horários.");
        return;
      }

      const diasAtualizados = [
        ...new Set([...existente.d, ...dias])
      ].sort((a, b) => a - b);

      await update(
        ref(db, `${base}/medicamentos/${existente.id}`),
        {
          horarios: [
            ...existente.h,
            horario,
          ].sort(),

          diasSemana: diasAtualizados,
        }
      );

      alert(
        "Horário adicionado. O estoque existente foi preservado."
      );

    } else {
      if (meds.length >= 12) {
        alert(
          "A caixa aceita até 12 medicamentos cadastrados."
        );
        return;
      }

      const pesoRestante = Number(
        (pesoUnitario * quantidadeInicial).toFixed(3)
      );

      await set(
        push(ref(db, `${base}/medicamentos`)),
        {
          nome,
          gaveta,
          horarios: [horario],
          diasSemana: dias,
          ativo: true,

          pesoUnitario,
          quantidadeInicial,
          quantidadeAtual: quantidadeInicial,
          pesoRestante,
        }
      );
    }

    $("#f").reset();

    document.querySelectorAll("#fd input").forEach((x) => {
      x.checked = true;
    });

    $("#fg").value = "1";

  } catch (err) {
    erroDb(err);
  }
};

/*------------------ LIMITES DOS SENSORES ------------------*/

function salvarLimites() {
  const tempMax = numeroValido($("#lt").value);
  const umidMax = numeroValido($("#lu").value);

  if (tempMax == null || umidMax == null) {
    return;
  }

  cfg = {
    tempMax,
    umidMax,
  };

  renderAlerts();
  renderEnv();

  clearTimeout(tCfg);

  tCfg = setTimeout(() => {
    update(
      ref(db, `${base}/configuracoes`),
      cfg
    ).catch(erroDb);
  }, 600);
}

$("#lt").oninput = salvarLimites;
$("#lu").oninput = salvarLimites;