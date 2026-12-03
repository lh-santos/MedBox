/*=============================================================
  MedBox IoT – firebase.js
  Único lugar com a configuração e a versão do Firebase.
  login.js e script.js importam tudo daqui.
  Precisa ser aberto por um servidor (ex.: Live Server do VS Code),
  porque módulos JavaScript não carregam em file://.
=============================================================*/

import { initializeApp } from "https://www.gstatic.com/firebasejs/10.14.1/firebase-app.js";
import {
  getAuth,
  onAuthStateChanged,
  signInWithEmailAndPassword,
  sendPasswordResetEmail,
  signOut,
} from "https://www.gstatic.com/firebasejs/10.14.1/firebase-auth.js";
import {
  getDatabase,
  ref,
  onValue,
  push,
  set,
  update,
  remove,
  query,
  orderByChild,
  limitToLast,
} from "https://www.gstatic.com/firebasejs/10.14.1/firebase-database.js";

const firebaseConfig = {
  apiKey: "AIzaSyDOahCPljqTdhq4NhRm-ty8EqM-9jut2fo",
  authDomain: "medbox-iot-7d0c0.firebaseapp.com",
  databaseURL: "https://medbox-iot-7d0c0-default-rtdb.firebaseio.com",
  projectId: "medbox-iot-7d0c0",
  storageBucket: "medbox-iot-7d0c0.firebasestorage.app",
  messagingSenderId: "330491485254",
  appId: "1:330491485254:web:857630f0cb7f8e38553e47",
};

const app = initializeApp(firebaseConfig);
export const auth = getAuth(app);
export const db = getDatabase(app);

export {
  onAuthStateChanged, signInWithEmailAndPassword, sendPasswordResetEmail, signOut,
  ref, onValue, push, set, update, remove, query, orderByChild, limitToLast,
};
