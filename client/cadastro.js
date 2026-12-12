import {
  auth,
  db,
  createUserWithEmailAndPassword,
  ref,
  set,
} from "../database/firebase.js";

const $ = (seletor) => document.querySelector(seletor);

const form = $("#fCadastro");
const mensagem = $("#msg");
const botao = $("#btnCadastro");

function mostrarMensagem(texto, erro = false) {
  mensagem.textContent = texto;
  mensagem.hidden = false;
  mensagem.classList.toggle("msg--error", erro);
}

form.addEventListener("submit", async (e) => {
  e.preventDefault();

  const nome = $("#nome").value.trim();
  const email = $("#email").value.trim();
  const senha = $("#senha").value;
  const confirmar = $("#confirmar").value;

  if (!nome) {
    mostrarMensagem("Digite seu nome.", true);
    return;
  }

  if (senha.length < 6) {
    mostrarMensagem("A senha precisa ter pelo menos 6 caracteres.", true);
    return;
  }

  if (senha !== confirmar) {
    mostrarMensagem("As senhas não são iguais.", true);
    return;
  }

  botao.disabled = true;
  botao.textContent = "Criando conta...";

  try {
    const resultado = await createUserWithEmailAndPassword(
      auth,
      email,
      senha
    );

    const usuario = resultado.user;

    await set(ref(db, `MedBox/usuarios/${usuario.uid}`), {
      nome: nome,
      email: usuario.email,
      configuracoes: {
        tempMax: 35,
        umidMax: 70
      }
    });

    mostrarMensagem("Conta criada! Entrando no MedBox...");

    setTimeout(() => {
      location.replace("dashboard.html");
    }, 1000);

  } catch (erro) {
    console.error(erro);

    const mensagens = {
      "auth/email-already-in-use": "Este e-mail já está cadastrado.",
      "auth/invalid-email": "Digite um e-mail válido.",
      "auth/weak-password": "Escolha uma senha mais segura.",
      "auth/network-request-failed": "Verifique sua conexão com a internet."
    };

    mostrarMensagem(
      mensagens[erro.code] || "Não foi possível criar a conta. Tente novamente.",
      true
    );

    botao.disabled = false;
    botao.textContent = "Criar conta";
  }
});