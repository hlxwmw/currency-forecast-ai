import { useEffect, useState } from 'react'

const API_URL = import.meta.env.VITE_API_URL

export default function App() {
  const [status, setStatus] = useState<'loading' | 'ok' | 'error'>('loading')

  useEffect(() => {
    fetch(`${API_URL}/api/health`)
      .then((res) => (res.ok ? res.json() : Promise.reject(res.status)))
      .then((data) => setStatus(data.status === 'ok' ? 'ok' : 'error'))
      .catch(() => setStatus('error'))
  }, [])

  return (
    <main className="flex min-h-screen flex-col items-center justify-center gap-4 bg-slate-50">
      <h1 className="text-3xl font-bold text-slate-800">Currency Forecast AI</h1>
      <p className="text-slate-600">
        Бекенд:{' '}
        {status === 'loading' && <span>перевіряю…</span>}
        {status === 'ok' && <span className="font-semibold text-emerald-600">працює ✓</span>}
        {status === 'error' && <span className="font-semibold text-red-600">недоступний ✗</span>}
      </p>
    </main>
  )
}