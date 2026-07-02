import { createApp } from 'vue'
import 'virtual:uno.css'

import App from './App.vue'
import router from './router.js'
import { i18n } from './i18n/index.js'
import './permission.js'

const app = createApp(App)

app.use(router)
app.use(i18n)

app.mount('#app')
