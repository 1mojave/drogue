(() => {
  if (window !== window.top || location.origin !== SITE) return;
  const store = window.localStorage;
  const host = window.chrome?.webview ?? window.webkit.messageHandlers.drogue;
  const tell = (kind, value = "") => host.postMessage(kind + value);

  if (location.pathname !== "/robots.txt") {
    let done = false;
    const note = (headers) => {
      const token = headers.get("authorization");
      if (done || !/^[\w-]+\.[\w-]+\.[\w-]+$/.test(token ?? "")) return;
      let about = {};
      try {
        about = JSON.parse(atob(headers.get("x-super-properties")));
      } catch {}
      const { os = "", browser = "", device = "" } = about;
      store.setItem("drogue", JSON.stringify({ token, about: { os, browser, device } }));
      done = true;
      tell("i");
    };
    const { open, send, setRequestHeader } = XMLHttpRequest.prototype;
    const seen = new WeakMap();
    XMLHttpRequest.prototype.open = function () {
      seen.set(this, new Headers());
      return open.apply(this, arguments);
    };
    XMLHttpRequest.prototype.setRequestHeader = function (name, value) {
      try {
        seen.get(this)?.set(name, value);
      } catch {}
      return setRequestHeader.apply(this, arguments);
    };
    XMLHttpRequest.prototype.send = function () {
      const headers = seen.get(this);
      if (headers) note(headers);
      return send.apply(this, arguments);
    };
    const ask = window.fetch;
    window.fetch = function (input, options) {
      try {
        note(new Headers(options?.headers ?? (input instanceof Request ? input.headers : undefined)));
      } catch {}
      return ask.apply(this, arguments);
    };
    return;
  }

  const saved = JSON.parse(store.getItem("drogue") ?? store.getItem("pullcord") ?? "null");
  if (!saved) return tell("o");

  let socket;
  const files = new Map();
  const connect = (url) => {
    const mine = new WebSocket(url);
    const last = socket;
    socket = mine;
    last?.close();
    mine.onmessage = (event) => mine === socket && tell("g", event.data);
    mine.onclose = (event) => mine === socket && tell("c", event.code);
  };
  const leave = () => {
    const last = socket;
    socket = undefined;
    last?.close();
  };
  const transmit = (frame) => {
    if (frame.op === 2 || frame.op === 6) frame.d.token = saved.token;
    if (frame.op === 2) frame.d.properties = saved.about;
    if (socket?.readyState === WebSocket.OPEN) socket.send(JSON.stringify(frame));
  };
  const collect = ({ id, file, part }) => {
    const held = files.get(id) ?? [];
    files.set(id, held);
    (held[file] ??= []).push(Uint8Array.from(atob(part), (letter) => letter.charCodeAt(0)));
  };
  const request = async ({ id, method, path, body, names }) => {
    const headers = { Authorization: saved.token };
    let payload;
    if (names.length) {
      payload = new FormData();
      payload.append("payload_json", JSON.stringify(body));
      names.forEach((name, index) => payload.append(`files[${index}]`, new Blob(files.get(id)?.[index] ?? []), name));
      files.delete(id);
    } else if (body !== null) {
      headers["Content-Type"] = "application/json";
      payload = JSON.stringify(body);
    }
    let answer = { id, status: 0, body: null };
    try {
      const signal = AbortSignal.timeout(names.length ? 600000 : 60000);
      const response = await fetch(`/api/v9${path}`, { method, headers, body: payload, signal });
      answer = { id, status: response.status, body: await response.json().catch(() => null) };
    } catch {}
    tell("r", JSON.stringify(answer));
  };
  window.drogue = (job) => {
    if (job.connect) connect(job.connect);
    else if (job.leave) leave();
    else if (job.frame) transmit(job.frame);
    else if (job.part !== undefined) collect(job);
    else if (job.path) request(job);
  };
  tell("y");
})();
