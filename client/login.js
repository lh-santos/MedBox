const $ = (s) => document.querySelector(s),
  RX = /^[^\s@]+@[^\s@]+\.[^\s@]+$/;
const views = ["vLogin", "vReset", "vOk"];
const show = (v) => {
  views.forEach((x) => ($("#" + x).hidden = x !== v));
  msg("");
};
function msg(t, bad) {
  const m = $("#msg");
  m.hidden = !t;
  m.textContent = t || "";
  m.classList.toggle("msg--error", !!bad);
}
function bad(inp, errEl, t) {
  $(errEl).textContent = t;
  $(inp).setAttribute("aria-invalid", !!t);
}
$("#eye").onclick = () => {
  const s = $("#pw").type === "password";
  $("#pw").type = s ? "text" : "password";
  $("#eye").textContent = s ? "Ocultar" : "Mostrar";
  $("#eye").setAttribute("aria-pressed", s);
};
$("#forgot").onclick = () => {
  $("#re").value = $("#em").value;
  show("vReset");
  $("#re").focus();
};
$("#back").onclick = () => {
  show("vLogin");
  $("#em").focus();
};
$("#fLogin").onsubmit = (e) => {
  e.preventDefault();
  msg("");
  const em = $("#em").value.trim(),
    pw = $("#pw").value;
  bad(
    "#em",
    "#eEm",
    !em
      ? "Digite seu e-mail."
      : !RX.test(em)
        ? "Digite um e-mail válido, como voce@exemplo.com."
        : "",
  );
  bad(
    "#pw",
    "#ePw",
    !pw
      ? "Digite sua senha."
      : pw.length < 6
        ? "A senha precisa ter ao menos 6 caracteres."
        : "",
  );
  if ($("#eEm").textContent || $("#ePw").textContent) {
    ($("#eEm").textContent ? $("#em") : $("#pw")).focus();
    return;
  }
  $("#go").disabled = true;
  $("#go").textContent = "Entrando…";
  // Demonstração: aqui entra a autenticação real (Firebase Authentication)
  setTimeout(() => {
    $("#go").disabled = false;
    $("#go").textContent = "Entrar";
    $("#okTxt").textContent = "Conectado como " + em + ".";
    show("vOk");
  }, 700);
};
$("#fReset").onsubmit = (e) => {
  e.preventDefault();
  const em = $("#re").value.trim();
  bad(
    "#re",
    "#eRe",
    !em
      ? "Digite seu e-mail."
      : !RX.test(em)
        ? "Digite um e-mail válido, como voce@exemplo.com."
        : "",
  );
  if ($("#eRe").textContent) return;
  msg("Se houver uma conta com " + em + ", você receberá o link em instantes.");
};
