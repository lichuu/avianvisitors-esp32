import { svelte } from "@sveltejs/vite-plugin-svelte"
import { defineConfig } from "vitest/config"

const server = process.env.AVIAN_SERVER ?? "http://localhost:18099"

export default defineConfig({
  plugins: [svelte()],
  server: {
    proxy: Object.fromEntries(
      ["/api", "/art", "/upstream", "/avian"].map((path) => [path, server]),
    ),
  },
  test: { environment: "node" },
})
