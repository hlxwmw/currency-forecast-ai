import { defineConfig } from 'vite'
import react from '@vitejs/plugin-react'
import tailwindcss from '@tailwindcss/vite'

export default defineConfig(({ command }) => ({
  plugins: [react(), tailwindcss()],
  // на GitHub Pages сайт живе за адресою /currency-forecast-ai/
  base: command === 'build' ? '/currency-forecast-ai/' : '/',
}))