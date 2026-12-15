// FX-Analytics UA — клієнтська логіка (Fetch API, async/await, Chart.js)

const API_BASE = window.FX_API_BASE || '';
let chart = null;
let tableRows = [];

function showError(message) {
  const box = document.getElementById('errorBox');
  box.textContent = message;
  box.hidden = !message;
}

async function fetchJson(url, options) {
  const res = await fetch(API_BASE + url, options);
  let data = null;
  try {
    data = await res.json();
  } catch (e) {
    throw new Error(`Сервер повернув некоректну відповідь (HTTP ${res.status})`);
  }
  if (!res.ok) {
    throw new Error(data && data.error ? data.error : `HTTP ${res.status}`);
  }
  return data;
}

function fmt(value, digits = 4) {
  return typeof value === 'number' ? value.toFixed(digits) : '—';
}

async function updateDashboard() {
  const code = document.getElementById('currencySelect').value;
  const days = document.getElementById('periodSelect').value;
  const horizon = document.getElementById('horizonSelect').value;
  const btn = document.getElementById('refreshBtn');
  btn.disabled = true;
  showError('');
  try {
    const [analyticsData, forecastData] = await Promise.all([
      fetchJson(`/api/v1/analytics?code=${code}&days=${days}&sma=5`),
      fetchJson(`/api/v1/forecast?code=${code}&horizon=${horizon}&model=holt`)
    ]);
    renderKpi(analyticsData, forecastData);
    renderCurrencyChart(analyticsData.series, forecastData.forecast, code);
    renderMetricsTable(analyticsData.series, forecastData.forecast);
  } catch (err) {
    showError(err.message);
  } finally {
    btn.disabled = false;
  }
}

function renderKpi(analytics, forecast) {
  const last = forecast.forecast[forecast.forecast.length - 1];
  document.getElementById('kpiRate').textContent = fmt(analytics.stats.last);
  document.getElementById('kpiForecast').textContent = last ? fmt(last.predicted) : '—';
  document.getElementById('kpiRsi').textContent = fmt(analytics.rsi_14, 1);
  document.getElementById('kpiVol').textContent = fmt(analytics.stats.volatility_pct, 3);
}

function renderCurrencyChart(series, forecast, code) {
  const labels = series.map(p => p.date).concat(forecast.map(p => p.target_date));
  const pad = arr => new Array(series.length).fill(null).concat(arr);
  // прогноз починається з останньої фактичної точки, щоб лінія була неперервною
  const lastRate = series.length ? series[series.length - 1].rate : null;
  const fcLine = new Array(series.length - 1).fill(null).concat([lastRate], forecast.map(p => p.predicted));

  const datasets = [
    { label: `${code}/UAH (НБУ)`, data: series.map(p => p.rate), borderColor: '#1f6feb', tension: 0.2, pointRadius: 2 },
    { label: 'SMA-5', data: series.map(p => p.sma), borderColor: '#d29922', borderDash: [4, 3], pointRadius: 0 },
    { label: 'EMA-12', data: series.map(p => p.ema), borderColor: '#8957e5', borderDash: [2, 2], pointRadius: 0 },
    { label: 'Прогноз (Холт)', data: fcLine, borderColor: '#2da44e', pointRadius: 2 },
    { label: 'Нижня межа 95%', data: pad(forecast.map(p => p.lower_95)), borderColor: 'rgba(45,164,78,0.35)', pointRadius: 0, fill: false },
    { label: 'Верхня межа 95%', data: pad(forecast.map(p => p.upper_95)), borderColor: 'rgba(45,164,78,0.35)', backgroundColor: 'rgba(45,164,78,0.12)', pointRadius: 0, fill: '-1' }
  ];

  if (chart) chart.destroy();
  chart = new Chart(document.getElementById('fxChart'), {
    type: 'line',
    data: { labels, datasets },
    options: {
      responsive: true,
      maintainAspectRatio: false,
      interaction: { mode: 'index', intersect: false },
      scales: { y: { title: { display: true, text: 'Гривень за одиницю валюти' } } }
    }
  });
}

function renderMetricsTable(series, forecast) {
  tableRows = series.map(p => [p.date, 'факт', p.rate, p.sma, p.ema, null, null])
    .concat(forecast.map(p => [p.target_date, 'прогноз', p.predicted, null, null, p.lower_95, p.upper_95]));
  const tbody = document.querySelector('#metricsTable tbody');
  tbody.innerHTML = '';
  for (const row of tableRows) {
    const tr = document.createElement('tr');
    if (row[1] === 'прогноз') tr.className = 'forecast-row';
    row.forEach((cell, i) => {
      const td = document.createElement('td');
      td.textContent = i < 2 ? cell : fmt(cell);
      tr.appendChild(td);
    });
    tbody.appendChild(tr);
  }
}

function exportCsv() {
  if (!tableRows.length) return;
  const header = 'date;type;value;sma;ema;lower_95;upper_95';
  const lines = tableRows.map(r => r.map(v => (v === null ? '' : v)).join(';'));
  const blob = new Blob(['﻿' + [header].concat(lines).join('\n')], { type: 'text/csv;charset=utf-8' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = `fx_${document.getElementById('currencySelect').value}_report.csv`;
  a.click();
  URL.revokeObjectURL(a.href);
}

function isoDate(d) {
  return d.toISOString().slice(0, 10);
}

async function syncRates() {
  const code = document.getElementById('currencySelect').value;
  const days = Number(document.getElementById('periodSelect').value);
  const end = new Date();
  const start = new Date(end.getTime() - days * 86400000);
  const badge = document.getElementById('syncStatus');
  badge.textContent = 'API НБУ: синхронізація…';
  showError('');
  try {
    const data = await fetchJson('/api/v1/rates/sync', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ code, start: isoDate(start), end: isoDate(end) })
    });
    badge.textContent = `API НБУ: синхронізовано (${data.processed})`;
    await updateDashboard();
  } catch (err) {
    badge.textContent = 'API НБУ: помилка';
    showError(err.message);
  }
}

async function checkHealth() {
  try {
    const h = await fetchJson('/api/health');
    document.getElementById('syncStatus').textContent =
      h.database === 'ok' ? 'API НБУ: готово' : 'БД недоступна';
  } catch (e) {
    document.getElementById('syncStatus').textContent = 'Сервер недоступний';
  }
}

document.addEventListener('DOMContentLoaded', () => {
  checkHealth();
  updateDashboard();
});
