import { configureClientErrorReporter } from '@/shared/libs/client_error_reporter.js'
import { configureFrontendObservability } from '@/shared/libs/frontend_observability.js'
import { env } from '@/shared/libs/env.js'
import { getBaseApi, getClientBaseApi } from '@/shared/libs/backend_config.js'
import { createApp } from 'vue'
import 'virtual:uno.css'

import App from './App.vue'
import router from './router.js'
import { i18n } from './i18n/index.js'
import { installPermissions } from './permission.js'

const app = createApp(App)

configureFrontendObservability({ app, router, appName: 'client', getBase: getClientBaseApi })
installPermissions()
app.use(router)
app.use(i18n)

configureClientErrorReporter({ appName: 'client', appInstance: app, router, getBase: getBaseApi, release: env.buildHash || env.appVersion })
app.mount('#app')
