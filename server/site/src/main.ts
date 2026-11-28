import "@fontsource/shippori-mincho/latin-500.css"
import "@fontsource/shippori-mincho/latin-700.css"
import "@fontsource-variable/hanken-grotesk"
import "./app.css"
import { mount } from "svelte"
import App from "./App.svelte"

const scheme = matchMedia("(prefers-color-scheme: dark)")
scheme.addEventListener("change", () => {
  document.documentElement.dataset.theme = scheme.matches ? "dark" : "light"
})

export default mount(App, { target: document.getElementById("app")! })
