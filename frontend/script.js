/* =============================================
   INVESTOPEDIA — script.js

   Frontend only talks to localhost:8080.
   All Alpha Vantage work is handled by the C++ backend.

   Browser → localhost:8080 → stockmarket.cpp → Alpha Vantage
   ============================================= */

const API = "http://localhost:8080";

let currentUser   = null;
let chartInstance = null;
let currentTicker = null;
let liveStockData = {};
let pollInterval  = null;

// =============================================
//  SERVER STATUS
// =============================================
let failCount = 0; // consecutive failures counter

function setServerStatus(online) {
  const dot    = document.getElementById("live-dot-span");
  const text   = document.getElementById("live-dot-text");
  const banner = document.getElementById("offline-banner");
  if (online) {
    failCount = 0; // reset on success
    dot.style.background = "var(--accent2)";
    dot.style.animation  = "pulse 1.6s ease-in-out infinite";
    text.textContent     = "LIVE";
    text.style.color     = "var(--accent2)";
    if (banner) banner.style.display = "none";
  } else {
    failCount++;
    // Sirf 3 consecutive failures ke baad offline dikhao
    if (failCount >= 3) {
      dot.style.background = "var(--red)";
      dot.style.animation  = "none";
      text.textContent     = "SERVER OFFLINE";
      text.style.color     = "var(--red)";
      if (banner) banner.style.display = "flex";
    }
  }
}

// =============================================
//  LIVE PRICES — fetched from backend every 2 seconds
// =============================================
async function fetchLiveStocks() {
  try {
    const res  = await fetch(`${API}/stocks`, { signal: AbortSignal.timeout(8000) });
    const data = await res.json();
    if (data.stocks) {
      data.stocks.forEach(s => { liveStockData[s.symbol] = s; });
      setServerStatus(true);
      updateTickerBar();
      updateMoverCards();
      updateCompanyTable();
      if (currentTicker && chartInstance) updatePriceTicker();
    }
  } catch {
    setServerStatus(false);
  }
}

// =============================================
//  CHART — price history data from backend
// =============================================
function loadChart() {
  const ticker = document.getElementById("company-select").value;
  if (!ticker) { alert("Please select a company first."); return; }
  currentTicker = ticker;

  const stock = liveStockData[ticker];
  if (!stock) {
    document.getElementById("chart-placeholder").innerHTML =
      `<p style="color:var(--red)">No data from server. Is stockmarket.exe running?</p>`;
    return;
  }

  drawChart(ticker, stock.history || []);
}

function drawChart(ticker, historyINR) {
  document.getElementById("chart-placeholder").classList.add("hidden");
  const canvas = document.getElementById("stockChart");
  canvas.classList.remove("hidden");

  // Labels: last N points
  const now    = new Date();
  const labels = historyINR.map((_, i) => {
    const d = new Date(now - (historyINR.length - 1 - i) * 2000);
    return d.toLocaleTimeString("en-IN", { hour: "2-digit", minute: "2-digit" });
  });

  const stock     = liveStockData[ticker];
  const priceINR  = stock ? Math.round(stock.priceINR) : historyINR[historyINR.length - 1];
  const changeINR = stock ? Math.round(stock.changeINR) : 0;
  const pct       = stock ? stock.changePercent : 0;
  const isUp      = changeINR >= 0;
  const hex       = getColor(ticker);

  // Update ticker info
  document.getElementById("ti-symbol").textContent = ticker;
  document.getElementById("ti-price").textContent  = formatINR(priceINR);
  const d = document.getElementById("ti-delta");
  d.textContent = `${isUp ? "+" : ""}${changeINR} (${pct.toFixed(2)}%)`;
  d.className   = `ticker-delta ${isUp ? "positive" : "negative"}`;
  document.getElementById("ti-vol").textContent = stock ? `Vol: ${(stock.volume / 1e6).toFixed(1)}M` : "";
  const cap = document.getElementById("ti-cap");
  cap.textContent  = "Alpha Vantage";
  cap.style.color  = "#4af0c4";
  cap.style.fontSize = ".7rem";
  document.getElementById("ticker-info").classList.remove("hidden");

  if (chartInstance) chartInstance.destroy();

  const ctx  = canvas.getContext("2d");
  const grad = ctx.createLinearGradient(0, 0, 0, 300);
  grad.addColorStop(0, hex + "33");
  grad.addColorStop(1, hex + "00");

  chartInstance = new Chart(ctx, {
    type: "line",
    data: {
      labels,
      datasets: [{
        label: ticker, data: historyINR,
        borderColor: hex, borderWidth: 2.5,
        backgroundColor: grad,
        pointRadius: 0, pointHoverRadius: 5,
        pointHoverBackgroundColor: hex,
        fill: true, tension: 0.35
      }]
    },
    options: {
      responsive: true, maintainAspectRatio: false,
      animation: { duration: 400 },
      interaction: { mode: "index", intersect: false },
      plugins: {
        legend: { display: false },
        tooltip: {
          backgroundColor: "#161c28", borderColor: "#1e2636", borderWidth: 1,
          titleColor: "#e8edf5", bodyColor: hex,
          titleFont: { family: "'DM Mono', monospace", size: 11 },
          bodyFont:  { family: "'DM Mono', monospace", size: 13, weight: "500" },
          padding: 12,
          callbacks: { label: ctx => ` ₹${ctx.parsed.y.toLocaleString("en-IN")}` }
        }
      },
      scales: {
        x: {
          grid:  { color: "#1e2636", drawBorder: false },
          ticks: { color: "#6b7691", font: { family: "'DM Mono', monospace", size: 10 }, maxTicksLimit: 6 }
        },
        y: {
          position: "right",
          grid:  { color: "#1a2030", drawBorder: false },
          ticks: { color: "#6b7691", font: { family: "'DM Mono', monospace", size: 10 },
                   callback: v => `₹${v.toLocaleString("en-IN")}` }
        }
      }
    }
  });

  document.getElementById("trade-panel").style.display = "flex";
  updateTradeCost();
}

// Update live price strip above chart without redrawing the chart
function updatePriceTicker() {
  const s = liveStockData[currentTicker]; if (!s) return;
  const p = Math.round(s.priceINR), c = Math.round(s.changeINR), up = c >= 0;
  document.getElementById("ti-price").textContent = formatINR(p);
  const d = document.getElementById("ti-delta");
  d.textContent = `${up ? "+" : ""}${c} (${s.changePercent.toFixed(2)}%)`;
  d.className   = `ticker-delta ${up ? "positive" : "negative"}`;
  // Append latest price point to chart data
  if (chartInstance ) {
    const now = new Date();
    chartInstance.data.labels.push(now.toLocaleTimeString("en-IN", { hour: "2-digit", minute: "2-digit" }));
    chartInstance.data.datasets[0].data.push(Math.round(s.priceINR));
    if (chartInstance.data.labels.length > 60) {
      chartInstance.data.labels.shift();
      chartInstance.data.datasets[0].data.shift();
    }
    chartInstance.update("none");
  }
  updateTradeCost();
}

// =============================================
//  NAVIGATION
// =============================================
function goTo(id) {
  const cur = document.querySelector(".screen.active");
  if (cur) {
    cur.classList.add("fade-out");
    setTimeout(() => { cur.classList.remove("active", "fade-out"); cur.style.display = "none"; }, 380);
  }
  setTimeout(() => {
    const next = document.getElementById(id);
    next.style.display = "flex";
    requestAnimationFrame(() => next.classList.add("active"));
  }, 200);
}

// =============================================
//  AUTH
// =============================================
async function handleLogin() {
  const username = document.getElementById("login-username").value.trim();
  const password = document.getElementById("login-password").value;
  const err      = document.getElementById("login-error");

  if (!username || !password) {
    err.textContent = "Please enter your username and password.";
    err.classList.remove("hidden"); return;
  }
  try {
    const res  = await fetch(`${API}/login`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username, password })
    });
    const data = await res.json();
    if (!data.success) {
      err.textContent = data.message || "Invalid credentials.";
      err.classList.remove("hidden");
      shake("#screen-login .auth-card"); return;
    }
    err.classList.add("hidden");
    currentUser = { username: data.username, name: data.name, balance: data.balance };
    enterMarket();
  } catch {
    err.textContent = "Server not found! Please run stockmarket.exe first.";
    err.classList.remove("hidden");
  }
}

async function handleRegister() {
  const name     = document.getElementById("reg-name").value.trim();
  const username = document.getElementById("reg-username").value.trim();
  const password = document.getElementById("reg-password").value;
  const balance  = parseFloat(document.getElementById("reg-balance").value);
  const err      = document.getElementById("reg-error");
  const suc      = document.getElementById("reg-success");
  if (!name || !username || !password) {
    err.textContent = "Please fill in all fields.";
    err.classList.remove("hidden");
    shake("#screen-register .auth-card"); return;
  }
  if (!balance || balance <= 0) {
    err.textContent = "Please enter a starting balance greater than 0.";
    err.classList.remove("hidden");
    shake("#screen-register .auth-card"); return;
  }
  try {
    const res  = await fetch(`${API}/register`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username, password, name, balance })
    });
    const data = await res.json();
    if (!data.success) { err.textContent = data.message || "Failed."; err.classList.remove("hidden"); return; }
    err.classList.add("hidden");
    suc.textContent = "Account created! Please login now."; suc.classList.remove("hidden");
    setTimeout(() => {
      suc.classList.add("hidden");
      ["reg-name", "reg-username", "reg-password", "reg-balance"].forEach(id => document.getElementById(id).value = "");
      goTo("screen-login");
    }, 1800);
  } catch {
    err.textContent = "Server not found!"; err.classList.remove("hidden");
  }
}

// =============================================
//  ADD / WITHDRAW MONEY MODAL
// =============================================
let moneyAction = "add"; // "add" or "withdraw"

function showMoneyModal(action) {
  if (!currentUser) return;
  moneyAction = action;
  document.getElementById("money-modal-title").textContent =
    action === "add" ? "Add Money" : "Withdraw Money";
  document.getElementById("money-modal-balance").textContent =
    "Current Balance: " + formatINR(currentUser.balance);
  document.getElementById("money-amount").value = "";
  document.getElementById("money-modal-msg").classList.add("hidden");
  document.getElementById("money-modal").classList.remove("hidden");
}

function closeMoneyModal() {
  document.getElementById("money-modal").classList.add("hidden");
}

async function handleMoneyAction() {
  const amount = parseFloat(document.getElementById("money-amount").value);
  const msgEl  = document.getElementById("money-modal-msg");

  if (!amount || amount <= 0) {
    msgEl.textContent = "Please enter a valid amount.";
    msgEl.style.background = "rgba(255,79,109,.1)";
    msgEl.style.color = "var(--red)";
    msgEl.classList.remove("hidden"); return;
  }

  if (moneyAction === "withdraw" && amount > currentUser.balance) {
    msgEl.textContent = "Insufficient balance!";
    msgEl.style.background = "rgba(255,79,109,.1)";
    msgEl.style.color = "var(--red)";
    msgEl.classList.remove("hidden"); return;
  }

  const endpoint = moneyAction === "add" ? "/addmoney" : "/withdraw";
  try {
    const res  = await fetch(`${API}${endpoint}`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: currentUser.username, amount })
    });
    const data = await res.json();
    if (!data.success) {
      msgEl.textContent = data.message || "Failed.";
      msgEl.style.background = "rgba(255,79,109,.1)";
      msgEl.style.color = "var(--red)";
      msgEl.classList.remove("hidden"); return;
    }
    currentUser.balance = data.balance;
    updateBalanceDisplay(data.balance);
    document.getElementById("money-modal-balance").textContent =
      "New Balance: " + formatINR(data.balance);
    msgEl.textContent = moneyAction === "add"
      ? `✅ Added ${formatINR(amount)} successfully!`
      : `✅ Withdrawn ${formatINR(amount)} successfully!`;
    msgEl.style.background = "rgba(74,240,196,.1)";
    msgEl.style.color = "var(--accent2)";
    msgEl.classList.remove("hidden");
    setTimeout(() => closeMoneyModal(), 1800);
  } catch {
    msgEl.textContent = "Server error!";
    msgEl.style.color = "var(--red)";
    msgEl.classList.remove("hidden");
  }
}

function handleLogout() {
  currentUser = null; currentTicker = null;
  if (chartInstance) { chartInstance.destroy(); chartInstance = null; }
  if (pollInterval)  { clearInterval(pollInterval); pollInterval = null; }
  document.getElementById("chart-placeholder").classList.remove("hidden");
  document.getElementById("chart-placeholder").innerHTML = `
    <svg viewBox="0 0 64 64" fill="none" stroke="currentColor" stroke-width="1.5" width="48" height="48">
      <polyline points="4 48 16 32 26 38 38 18 50 24 60 8"/>
      <line x1="4" y1="56" x2="60" y2="56"/>
    </svg><p>Select a company and click <strong>Show Chart</strong></p>`;
  document.getElementById("stockChart").classList.add("hidden");
  document.getElementById("ticker-info").classList.add("hidden");
  document.getElementById("trade-panel").style.display = "none";
  document.getElementById("company-select").value = "";
  document.getElementById("login-username").value = "";
  document.getElementById("login-password").value = "";
  goTo("screen-login");
}

async function enterMarket() {
  document.getElementById("user-display").textContent = currentUser.name || currentUser.username;
  document.getElementById("user-avatar").textContent  = (currentUser.name || currentUser.username)[0].toUpperCase();
  updateBalanceDisplay(currentUser.balance);
  goTo("screen-market");
  await fetchLiveStocks();
  await loadPortfolio();
  if (pollInterval) clearInterval(pollInterval);
  pollInterval = setInterval(fetchLiveStocks, 2000);
}

function shake(sel) {
  const el = document.querySelector(sel); if (!el) return;
  el.style.animation = "none"; el.offsetHeight; el.style.animation = "shake .4s ease";
}
document.head.insertAdjacentHTML("beforeend", `<style>
@keyframes shake {
  0%,100%{ transform:translateX(0) }
  20%    { transform:translateX(-8px) }
  40%    { transform:translateX(8px) }
  60%    { transform:translateX(-5px) }
  80%    { transform:translateX(5px) }
}
</style>`);
document.addEventListener("keydown", e => {
  if (e.key !== "Enter") return;
  if (document.getElementById("screen-login").classList.contains("active")) handleLogin();
  if (document.getElementById("screen-register").classList.contains("active")) handleRegister();
});

// =============================================
//  HELPERS
// =============================================
function formatINR(n) { return "₹" + Math.round(n).toLocaleString("en-IN"); }
function updateBalanceDisplay(b) { document.getElementById("stat-balance").textContent = formatINR(b); }
function getColor(t) {
  return { AAPL:"#c8f135", MSFT:"#4af0c4", GOOGL:"#ff4f6d", AMZN:"#c8f135",
           TSLA:"#ff4f6d", NVDA:"#c8f135", META:"#4af0c4", NFLX:"#c8f135",
           AMD:"#4af0c4",  INTC:"#ff4f6d" }[t] || "#c8f135";
}

// =============================================
//  TICKER BAR
// =============================================
function updateTickerBar() {
  const items = Object.values(liveStockData); if (!items.length) return;
  const html  = [...items, ...items].map(s => {
    const up = s.changeINR >= 0;
    return `<span>${s.symbol} <strong class="${up ? "t-up" : "t-down"}">₹${Math.round(s.priceINR).toLocaleString("en-IN")}</strong>
            <span class="${up ? "t-up" : "t-down"}">${up ? "▲" : "▼"}</span></span>`;
  }).join("");
  ["ticker-track", "ticker-track-2"].forEach(id => {
    const el = document.getElementById(id); if (el) el.innerHTML = html;
  });
}

// =============================================
//  MOVERS
// =============================================
function updateMoverCards() {
  const grid  = document.getElementById("movers-grid");
  const items = Object.values(liveStockData); if (!items.length) return;
  grid.innerHTML = [...items]
    .sort((a, b) => Math.abs(b.changePercent) - Math.abs(a.changePercent))
    .map(s => {
      const up = s.changeINR >= 0;
      return `<div class="mover-card" onclick="selectMover('${s.symbol}')">
        <div class="mover-ticker">${s.symbol}</div>
        <div class="mover-price">${formatINR(Math.round(s.priceINR))}</div>
        <div class="mover-change ${up ? "up" : "down"}">${up ? "▲" : "▼"} ${Math.abs(s.changePercent).toFixed(2)}%</div>
      </div>`;
    }).join("");
}

function selectMover(sym) {
  document.getElementById("company-select").value = sym;
  currentTicker = sym;
  loadChart();
  document.querySelector(".chart-panel").scrollIntoView({ behavior: "smooth" });
}

function setTimeframe(btn, tf) {
  document.querySelectorAll(".tf-btn").forEach(b => b.classList.remove("active"));
  btn.classList.add("active");
  if (currentTicker) loadChart();
}

// =============================================
//  TRADE COST
// =============================================
function updateTradeCost() {
  if (!currentTicker) return;
  const qty = parseInt(document.getElementById("trade-qty").value) || 0;
  const s   = liveStockData[currentTicker]; if (!s) return;
  document.getElementById("trade-cost").textContent = formatINR(Math.round(s.priceINR) * qty);
}
document.addEventListener("DOMContentLoaded", () => {
  const q = document.getElementById("trade-qty");
  if (q) q.addEventListener("input", updateTradeCost);

  // Nav tab click — portfolio tab (index 1) pe click karo to fresh data aaye
  const navItems = document.querySelectorAll(".nav-item");
  navItems.forEach((item, index) => {
    item.addEventListener("click", () => {
      navItems.forEach(n => n.classList.remove("active"));
      item.classList.add("active");
      if (index === 1 && currentUser) loadPortfolio();
    });
  });
});

// Har 3 second mein portfolio auto-refresh
setInterval(() => { if (currentUser) loadPortfolio(); }, 3000);

// =============================================
//  COMPANY TABLE — live prices, below chart
// =============================================
const DEFAULT_STOCKS = [
  {symbol:"AAPL", name:"Apple Inc.",      priceINR:14545, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"GOOGL",name:"Google Inc.",     priceINR:11516, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"MSFT", name:"Microsoft Corp.", priceINR:27427, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"TSLA", name:"Tesla Inc.",      priceINR:17454, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"AMZN", name:"Amazon Inc.",     priceINR:12101, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"NVDA", name:"NVIDIA Corp.",    priceINR:39964, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"META", name:"Meta Platforms",  priceINR:25750, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"NFLX", name:"Netflix Inc.",    priceINR:40304, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"AMD",  name:"AMD Inc.",        priceINR:10154, changeINR:0, changePercent:0, volume:1000000},
  {symbol:"INTC", name:"Intel Corp.",     priceINR:3718,  changeINR:0, changePercent:0, volume:1000000}
];

function updateCompanyTable() {
  const tbody = document.getElementById("company-table-body");
  if (!tbody) return;
  // Live data aane tak default prices dikhao
  const items = Object.values(liveStockData).length
    ? Object.values(liveStockData)
    : DEFAULT_STOCKS;
  tbody.innerHTML = items.map(s => {
    const up = s.changeINR >= 0;
    return `<tr onclick="selectMover('${s.symbol}')" style="cursor:pointer">
      <td><strong>${s.symbol}</strong></td>
      <td>${s.name || ""}</td>
      <td>${formatINR(Math.round(s.priceINR))}</td>
      <td class="${up ? "pnl-pos" : "pnl-neg"}">${s.changeINR !== 0 ? (up ? "▲" : "▼") + " " + formatINR(Math.round(Math.abs(s.changeINR))) : "—"}</td>
      <td class="${up ? "pnl-pos" : "pnl-neg"}">${s.changePercent !== 0 ? (up ? "+" : "") + s.changePercent.toFixed(2) + "%" : "—"}</td>
      <td>${(s.volume / 1e6).toFixed(1)}M</td>
    </tr>`;
  }).join("");
}

// =============================================
//  BUY
// =============================================
async function handleBuy() {
  if (!currentUser || !currentTicker) return;
  const qty = parseInt(document.getElementById("trade-qty").value);
  if (!qty || qty <= 0) { showMsg("Please enter a valid quantity.", false); return; }
  const s = liveStockData[currentTicker];
  if (!s) { showMsg("Price data not available!", false); return; }
  const price = Math.round(s.priceINR);
  try {
    const res  = await fetch(`${API}/buy`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: currentUser.username, ticker: currentTicker, quantity: qty, price })
    });
    const data = await res.json();
    if (!data.balance) { showMsg(data.message || "Buy failed.", false); return; }
    currentUser.balance = data.balance;
    updateBalanceDisplay(data.balance);
    showMsg(`✅ Bought ${qty}x ${currentTicker} @ ${formatINR(price)}`, true);
    renderPortfolioData(data);
    loadTradeHistory();
  } catch { showMsg("Server error!", false); }
}

// =============================================
//  SELL
// =============================================
async function handleSell() {
  if (!currentUser || !currentTicker) return;
  const qty = parseInt(document.getElementById("trade-qty").value);
  if (!qty || qty <= 0) { showMsg("Please enter a valid quantity.", false); return; }
  const s = liveStockData[currentTicker];
  if (!s) { showMsg("Price data not available!", false); return; }
  const price = Math.round(s.priceINR);
  try {
    const res  = await fetch(`${API}/sell`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: currentUser.username, ticker: currentTicker, quantity: qty, price })
    });
    const data = await res.json();
    if (!data.balance) { showMsg(data.message || "Sell failed.", false); return; }
    currentUser.balance = data.balance;
    updateBalanceDisplay(data.balance);
    showMsg(`✅ Sold ${qty}x ${currentTicker} @ ${formatINR(price)}`, true);
    renderPortfolioData(data);
    loadTradeHistory();
  } catch { showMsg("Server error!", false); }
}

function showMsg(msg, ok) {
  const el = document.getElementById("trade-msg");
  el.textContent = msg;
  el.style.background = ok ? "rgba(74,240,196,.1)"           : "rgba(255,79,109,.1)";
  el.style.border     = ok ? "1px solid rgba(74,240,196,.3)" : "1px solid rgba(255,79,109,.3)";
  el.style.color      = ok ? "var(--accent2)"                : "var(--red)";
  el.classList.remove("hidden");
  setTimeout(() => el.classList.add("hidden"), 3500);
}

// =============================================
//  TRADE HISTORY — per-user, last 5, from /trades
// =============================================
async function loadTradeHistory() {
  if (!currentUser) return;
  try {
    const res  = await fetch(`${API}/trades?username=${encodeURIComponent(currentUser.username)}`);
    const data = await res.json();
    renderTradeHistory(data.trades || []);
  } catch {
    renderTradeHistory([]);
  }
}

function renderTradeHistory(trades) {
  const emptyEl = document.getElementById("trades-empty");
  const tableEl = document.getElementById("trades-table");
  const tbody   = document.getElementById("trades-tbody");
  if (!emptyEl || !tableEl || !tbody) return;

  if (!trades.length) {
    emptyEl.classList.remove("hidden");
    tableEl.classList.add("hidden");
    return;
  }

  emptyEl.classList.add("hidden");
  tableEl.classList.remove("hidden");

  // Show most recent first
  const reversed = [...trades].reverse();
  tbody.innerHTML = reversed.map(t => {
    const isBuy = t.type === "BUY";
    return `<tr>
      <td><span style="color:${isBuy ? "var(--accent2)" : "var(--red)"};font-weight:700;">${t.type}</span></td>
      <td><strong>${t.symbol}</strong></td>
      <td>${t.quantity}</td>
      <td>${formatINR(Math.round(parseFloat(t.price)))}</td>
      <td>${formatINR(Math.round(parseFloat(t.total)))}</td>
      <td style="color:#6b7691;font-size:.82rem;">${t.time}</td>
    </tr>`;
  }).join("");
}

// =============================================
//  PORTFOLIO
// =============================================
async function loadPortfolio() {
  if (!currentUser) return;
  try {
    const res  = await fetch(`${API}/portfolio?username=${encodeURIComponent(currentUser.username)}`);
    const data = await res.json();
    currentUser.balance = data.balance;
    updateBalanceDisplay(data.balance);
    renderPortfolioData(data);
  } catch {}
  loadTradeHistory();
}

function renderPortfolioData(data) {
  const portfolio = data.portfolio || [];
  const emptyEl   = document.getElementById("portfolio-empty");
  const tableEl   = document.getElementById("portfolio-table");
  const tbody     = document.getElementById("portfolio-tbody");
  document.getElementById("stat-positions").textContent = portfolio.length;
  if (!portfolio.length) { emptyEl.classList.remove("hidden"); tableEl.classList.add("hidden"); return; }
  emptyEl.classList.add("hidden"); tableEl.classList.remove("hidden");
  let pnl = 0;
  tbody.innerHTML = portfolio.map(item => {
    const live = liveStockData[item.ticker];
    const cur  = live ? Math.round(live.priceINR) : item.avgBuyPrice;
    const p    = (cur - item.avgBuyPrice) * item.quantity;
    pnl += p;
    return `<tr>
      <td><strong>${item.ticker}</strong></td>
      <td>${item.quantity}</td>
      <td>${formatINR(item.avgBuyPrice)}</td>
      <td>${formatINR(cur)}</td>
      <td class="${p >= 0 ? "pnl-pos" : "pnl-neg"}">${p >= 0 ? "+" : ""}${formatINR(Math.round(p))}</td>
    </tr>`;
  }).join("");
  const pl = document.getElementById("stat-pnl");
  const pc = document.getElementById("stat-pnl-change");
  pl.textContent = (pnl >= 0 ? "+" : "") + formatINR(Math.round(pnl));
  pl.style.color = pnl >= 0 ? "var(--accent)" : "var(--red)";
  pc.textContent = pnl >= 0 ? "Profit" : "Loss";
  pc.className   = "stat-change " + (pnl >= 0 ? "positive" : "negative");
}

// =============================================
//  INIT
// =============================================
document.querySelectorAll(".screen").forEach(s => {
  s.style.display = s.id === "screen-login" ? "flex" : "none";
});
document.getElementById("screen-login").classList.add("active");

// Ping backend every 3 seconds — works on login screen too, before user logs in
// Login screen pe bhi stocks fetch karo taaki table data dikhe
setInterval(async () => {
  if (currentUser) return; // market screen pe fetchLiveStocks handle karta hai
  try {
    const res = await fetch(`${API}/stocks`, { signal: AbortSignal.timeout(8000) });
    const data = await res.json();
    if (data.stocks) {
      data.stocks.forEach(s => { liveStockData[s.symbol] = s; });
      setServerStatus(true);
      updateCompanyTable();
    }
  } catch { setServerStatus(false); }
}, 3000);

// Page load hone ke 1 sec baad bhi ek baar fetch karo
setTimeout(async () => {
  try {
    const res = await fetch(`${API}/stocks`, { signal: AbortSignal.timeout(8000) });
    const data = await res.json();
    if (data.stocks) {
      data.stocks.forEach(s => { liveStockData[s.symbol] = s; });
      setServerStatus(true);
      updateCompanyTable();
    }
  } catch {}
}, 1000);