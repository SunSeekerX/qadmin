<template>
  <div class="login">
    <div class="fixed top-4 right-4 z-50 flex items-center gap-3">
      <BackendSwitcher />
      <div class="theme-toggle" @click="toggleDark()">
        <i v-if="isDark" class="i-lucide-sun w-[18px] h-[18px]" />
        <i v-else class="i-lucide-moon w-[18px] h-[18px]" />
      </div>
    </div>
    <el-form ref="loginRef" :model="loginForm" :rules="loginRules" class="login-form">
      <h3 class="mx-auto mb-[30px] text-center text-[var(--admin-text-secondary)]">qadmin</h3>
      <el-form-item prop="tenantId" v-if="tenantEnable">
        <el-select v-model="loginForm.tenantId" filterable size="large" placeholder="搜索并选择租户" class="w-full" @visible-change="onTenantDropdown">
          <template #prefix><Icon icon="lucide:network" class="el-input__icon input-icon" /></template>
          <el-option v-for="item in tenantOptions" :key="item.tenantId" :label="item.name" :value="item.tenantId" />
        </el-select>
      </el-form-item>
      <el-form-item prop="username">
        <el-input v-model="loginForm.username" type="text" size="large" auto-complete="off" placeholder="账号">
          <template #prefix><Icon icon="lucide:user" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="password">
        <el-input
          v-model="loginForm.password"
          type="password"
          size="large"
          auto-complete="off"
          placeholder="密码"
          @keyup.enter="handleLogin"
        >
          <template #prefix><Icon icon="lucide:lock" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="code" v-if="captchaEnabled">
        <el-input
          v-model="loginForm.code"
          size="large"
          auto-complete="off"
          placeholder="验证码"
          style="width: 63%"
          @keyup.enter="handleLogin"
        >
          <template #prefix><Icon icon="lucide:shield-check" class="el-input__icon input-icon" /></template>
        </el-input>
        <div class="login-code cursor-pointer" v-html="codeUrl" @click="getCode"></div>
      </el-form-item>
      <el-checkbox v-model="loginForm.rememberMe" style="margin: 0 0 25px">记住密码</el-checkbox>
      <el-form-item style="width: 100%">
        <el-button :loading="loading" size="large" type="primary" style="width: 100%" @click.prevent="handleLogin">
          <span v-if="!loading">登 录</span>
          <span v-else>登 录 中...</span>
        </el-button>
        <div style="float: right" v-if="register">
          <router-link class="link-type" :to="'/admin/register'">立即注册</router-link>
        </div>
      </el-form-item>
    </el-form>
  </div>
</template>

<script setup>
import { getCodeImg, checkCaptchaRequired, getTenantSimpleList, getTenantIdByWebsite } from '@/admin/libs/http_api.js'
import { storage, LoginKeys } from '@/shared/libs/storage/index.js'
import { encrypt, decrypt } from '@/admin/libs/jsencrypt.js'
import useUserStore from '@/admin/store/modules/user.js'
import { isDark, toggleDark } from '@/admin/libs/dark_mode.js'
import { env } from '@/shared/libs/env.js'
import BackendSwitcher from '@/admin/components/BackendSwitcher/index.vue'
import { backendId, customUrl } from '@/shared/libs/backend_config.js'

const userStore = useUserStore()
const route = useRoute()
const router = useRouter()
const { proxy } = getCurrentInstance()

const loginForm = ref({
  username: 'admin',
  password: 'admin123',
  rememberMe: false,
  code: '',
  uuid: '',
  tenantId: '',
})

// 多租户开关（与后端 TENANT_ENABLE 保持一致），关闭时隐藏租户选择并跳过校验
const tenantEnable = env.tenantEnable

const loginRules = {
  ...(tenantEnable ? { tenantId: [{ required: true, trigger: 'change', message: '请选择租户' }] } : {}),
  username: [{ required: true, trigger: 'blur', message: '请输入您的账号' }],
  password: [{ required: true, trigger: 'blur', message: '请输入您的密码' }],
  code: [{ required: true, trigger: 'change', message: '请输入验证码' }],
}

const codeUrl = ref('')
const loading = ref(false)
// 租户下拉列表
const tenantOptions = ref([])
// 验证码开关：默认不需要，仅后端要求（同 IP 登录失败达阈值）时 getCode 拉到 captchaEnabled=true 才显示
const captchaEnabled = ref(false)
// 注册开关
const register = ref(false)
const redirect = ref(undefined)
// 请求代次：每次发起对应请求时递增，旧请求回来发现代次已变则丢弃
let captchaGen = 0
let codeGen = 0
let tenantGen = 0

watch(
  route,
  (newRoute) => {
    redirect.value = newRoute.query && newRoute.query.redirect
  },
  { immediate: true },
)

// 切换后端端点后重拉验证码和租户列表（请求基址实时读 backendId，旧数据配不上新后端）
watch([backendId, customUrl], () => {
  captchaGen++
  codeGen++
  tenantGen++
  captchaEnabled.value = false
  codeUrl.value = ''
  loginForm.value.uuid = ''
  tenantOptions.value = []
  loginForm.value.tenantId = ''
  checkNeedCaptcha()
  if (tenantEnable) getTenantList()
})

function handleLogin() {
  proxy.$refs.loginRef.validate(async (valid) => {
    if (valid) {
      loading.value = true
      // 勾选记住密码：存入统一 storage(localStorage, 描述符带 30 天 ttl)
      if (loginForm.value.rememberMe) {
        storage.set(LoginKeys.rememberUsername, loginForm.value.username)
        storage.set(LoginKeys.rememberPassword, encrypt(loginForm.value.password))
        storage.set(LoginKeys.rememberMe, loginForm.value.rememberMe)
      } else {
        // 否则移除
        storage.remove(LoginKeys.rememberUsername)
        storage.remove(LoginKeys.rememberPassword)
        storage.remove(LoginKeys.rememberMe)
      }
      const ok = await userStore.login(loginForm.value)
      if (!ok) {
        loading.value = false
        checkNeedCaptcha()
        return
      }
      const query = route.query
      const otherQueryParams = Object.keys(query).reduce((acc, cur) => {
        if (cur !== 'redirect') {
          acc[cur] = query[cur]
        }
        return acc
      }, {})
      router.push({ path: redirect.value || '/admin/dashboard', query: otherQueryParams })
    }
  })
}

// 是否需要验证码由后端按 IP 失败次数判定（失败达阈值才要）：跨后端统一走 /check-captcha-required，需要才取图显示
async function checkNeedCaptcha() {
  const gen = ++captchaGen
  const res = await checkCaptchaRequired()
  if (gen !== captchaGen) return
  if (!res || !(res.data ?? res).captchaRequired) {
    captchaEnabled.value = false
    codeUrl.value = ''
    loginForm.value.uuid = ''
    return
  }
  getCode()
}

async function getCode() {
  const gen = ++codeGen
  const res = await getCodeImg()
  if (gen !== codeGen) return
  if (!res) {
    captchaEnabled.value = false
    codeUrl.value = ''
    loginForm.value.uuid = ''
    return
  }
  const body = res.data ?? res
  captchaEnabled.value = !!(body.img && body.uuid)
  if (captchaEnabled.value) {
    codeUrl.value = normalizeCaptchaHtml(body.img)
    loginForm.value.uuid = body.uuid
  } else {
    codeUrl.value = ''
    loginForm.value.uuid = ''
  }
}

function normalizeCaptchaHtml(img) {
  if (!img) return ''
  const raw = String(img)
  return raw.includes('<svg') ? raw : `<img src="data:image/png;base64,${raw}" alt="captcha" />`
}

function getCookie() {
  const username = storage.get(LoginKeys.rememberUsername, undefined)
  const password = storage.get(LoginKeys.rememberPassword, undefined)
  const rememberMe = storage.get(LoginKeys.rememberMe, undefined)
  loginForm.value = {
    ...loginForm.value,
    username: username === undefined ? loginForm.value.username : username,
    password: password === undefined ? loginForm.value.password : decrypt(password),
    rememberMe: rememberMe === undefined ? false : Boolean(rememberMe),
  }
}

// 组件卸载标记 + 重试定时器：卸载后停止重试与状态回写，避免越界异步写入
let unmounted = false
let tenantRetryTimer = null

// 拉取启用租户列表；优先按访问域名自动定位，否则默认选中第一个
async function getTenantList(retries = 3) {
  if (!tenantEnable || unmounted) return
  const gen = ++tenantGen
  const res = await getTenantSimpleList()
  if (gen !== tenantGen || unmounted) return
  if (!res) {
    if (retries > 0) tenantRetryTimer = setTimeout(() => getTenantList(retries - 1), 1500)
    return
  }
  tenantOptions.value = res.data || []
  if (tenantOptions.value.length && (loginForm.value.tenantId === '' || loginForm.value.tenantId === undefined || loginForm.value.tenantId === null)) {
    loginForm.value.tenantId = tenantOptions.value[0].tenantId
  }
  const r = await getTenantIdByWebsite(window.location.hostname)
  if (gen === tenantGen && !unmounted && r && r.data !== null && r.data !== undefined) loginForm.value.tenantId = r.data
}

// 打开租户下拉时若列表仍为空，重新拉取——自动重试耗尽后的手动恢复路径，免整页刷新
function onTenantDropdown(visible) {
  if (visible && !tenantOptions.value.length) getTenantList()
}

checkNeedCaptcha()
getCookie()
getTenantList()

// 卸载时停止租户重试定时器，防止已卸载组件继续异步回写
onBeforeUnmount(() => {
  unmounted = true
  clearTimeout(tenantRetryTimer)
})
</script>

<style lang="scss" scoped>
.login {
  display: flex;
  align-items: center;
  justify-content: center;
  height: 100%;
  padding: 16px;
  background-color: var(--admin-bg-page);
  background-image: var(--admin-auth-gradient);
  transition: background-color 0.3s, background-image 0.3s;
}

.theme-toggle {
  width: 36px;
  height: 36px;
  display: flex;
  align-items: center;
  justify-content: center;
  border-radius: 50%;
  cursor: pointer;
  background: var(--admin-bg-surface);
  color: var(--admin-text-secondary);
  box-shadow: var(--admin-shadow);
  transition: all 0.3s;

  &:hover {
    background: var(--admin-bg-surface-alt);
    color: var(--admin-text-primary);
  }
}

.login-form {
  width: 100%;
  max-width: 400px;
  padding: 25px 25px 5px;
  border-radius: 6px;
  background: var(--admin-bg-surface);
  border: 1px solid var(--admin-border);
  box-shadow: var(--admin-shadow);
  transition: background 0.3s, border-color 0.3s, box-shadow 0.3s;

  .el-input {
    height: 40px;

    input {
      height: 40px;
    }
  }

  .input-icon {
    width: 14px;
    height: 39px;
    margin-left: 0;
  }
}

.login-tip {
  color: #bfbfbf;
  font-size: var(--admin-font-reference, 14px);
  text-align: center;
}

.login-code {
  width: 33%;
  height: 40px;
  float: right;

  img {
    vertical-align: middle;
    cursor: pointer;
  }
}

.el-login-footer {
  position: fixed;
  bottom: 0;
  width: 100%;
  height: 40px;
  color: #fff;
  font-family: var(--t-font-family);
  font-size: var(--admin-font-reference, 14px);
  letter-spacing: 1px;
  line-height: 40px;
  text-align: center;
}

.login-code-img {
  height: 40px;
  padding-left: 12px;
}
</style>
