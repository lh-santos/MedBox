import {
  auth, onAuthStateChanged, signInWithEmailAndPassword, sendPasswordResetEmail,
} from "../database/firebase.js";

const $ = (s) => document.querySelector(s);
const RX = /^[^\s@]+@[^\s@]+\.[^\s@]+$/;
const views = ["vLogin", "vReset", "vOk"];

const show = (v) => {
  views.forEach((x) => ($("#" + x).hidden = x !== v));
  msg("");
};

function msg(t, erro) {
  const m = $("#msg");
  m.hidden = !t;
  m.textContent = t || "";
  m.classList.toggle("msg--error", !!erro);
}

function campo(inp, errEl, t) {
  $(errEl).textContent = t;
  $(inp).setAttribute("aria-invalid", !!t);
}

function erroAuth(e) {
  const c = e.code || "";
  if (["auth/invalid-credential", "auth/wrong-password", "auth/user-not-found", "auth/invalid-login-credentials"].includes(c))
    return "E-mail ou senha incorretos.";
  if (c === "auth/too-many-requests") return "Muitas tentativas. Aguarde alguns minutos e tente de novo.";
  if (c === "auth/network-request-failed") return "Sem conexão com a internet.";
  if (c === "auth/user-disabled") return "Esta conta foi desativada.";
  if (c === "auth/invalid-email") return "E-mail inválido.";
  return "Não foi possível concluir. Tente novamente.";
}

const validaEmail = (v) => (!v ? "Digite seu e-mail." : !RX.test(v) ? "Digite um e-mail válido, como voce@exemplo.com." : "");

// Quem já está conectado vai direto para o dashboard
onAuthStateChanged(auth, (u) => { if (u) location.replace("dashboard.html"); });

$("#eye").onclick = () => {
  const s = $("#pw").type === "password";
  $("#pw").type = s ? "text" : "password";
  $("#eye").textContent = s ? "Ocultar" : "Mostrar";
  $("#eye").setAttribute("aria-pressed", s);
};
$("#forgot").onclick = () => { $("#re").value = $("#em").value; show("vReset"); $("#re").focus(); };
$("#back").onclick = () => { show("vLogin"); $("#em").focus(); };

$("#fLogin").onsubmit = async (e) => {
  e.preventDefault();
  msg("");
  const em = $("#em").value.trim(), pw = $("#pw").value;
  campo("#em", "#eEm", validaEmail(em));
  campo("#pw", "#ePw", !pw ? "Digite sua senha." : pw.length < 6 ? "A senha precisa ter ao menos 6 caracteres." : "");
  if ($("#eEm").textContent || $("#ePw").textContent) {
    ($("#eEm").textContent ? $("#em") : $("#pw")).focus();
    return;
  }
  $("#go").disabled = true;
  $("#go").textContent = "Entrando…";
  try {
    await signInWithEmailAndPassword(auth, em, pw);
    location.replace("dashboard.html");
  } catch (err) {
    msg(erroAuth(err), true);
    $("#go").disabled = false;
    $("#go").textContent = "Entrar";
  }
};

$("#fReset").onsubmit = async (e) => {
  e.preventDefault();
  const em = $("#re").value.trim();
  campo("#re", "#eRe", validaEmail(em));
  if ($("#eRe").textContent) return;
  try {
    await sendPasswordResetEmail(auth, em);
    msg("Se houver uma conta com " + em + ", você receberá o link em instantes.");
  } catch (err) {
    msg(erroAuth(err), true);
  }
};
