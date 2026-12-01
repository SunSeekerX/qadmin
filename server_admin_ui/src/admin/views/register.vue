<template>
  <div class="register">
    <el-form ref="registerRef" :model="registerForm" :rules="registerRules" class="register-form">
      <h3 class="title">qadmin</h3>
      <el-form-item prop="name">
        <el-input v-model="registerForm.name" type="text" size="large" auto-complete="off" placeholder="租户名称">
          <template #prefix><Icon icon="lucide:building-2" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="contactName">
        <el-input v-model="registerForm.contactName" type="text" size="large" auto-complete="off" placeholder="联系人（选填）">
          <template #prefix><Icon icon="lucide:contact" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="contactMobile">
        <el-input v-model="registerForm.contactMobile" type="text" size="large" auto-complete="off" placeholder="联系手机（选填）">
          <template #prefix><Icon icon="lucide:phone" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="username">
        <el-input v-model="registerForm.username" type="text" size="large" auto-complete="off" placeholder="账号">
          <template #prefix><Icon icon="lucide:user" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="password">
        <el-input
          v-model="registerForm.password"
          type="password"
          size="large"
          auto-complete="off"
          placeholder="密码"
          @keyup.enter="handleRegister"
        >
          <template #prefix><Icon icon="lucide:lock" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="confirmPassword">
        <el-input
          v-model="registerForm.confirmPassword"
          type="password"
          size="large"
          auto-complete="off"
          placeholder="确认密码"
          @keyup.enter="handleRegister"
        >
          <template #prefix><Icon icon="lucide:lock" class="el-input__icon input-icon" /></template>
        </el-input>
      </el-form-item>
      <el-form-item prop="code" v-if="captchaEnabled">
        <el-input
          size="large"
          v-model="registerForm.code"
          auto-complete="off"
          placeholder="验证码"
          style="width: 63%"
          @keyup.enter="handleRegister"
        >
          <template #prefix><Icon icon="lucide:shield-check" class="el-input__icon input-icon" /></template>
        </el-input>
        <div class="register-code cursor-pointer" v-html="codeUrl" @click="getCode"></div>
      </el-form-item>
      <el-form-item style="width: 100%">
        <el-button :loading="loading" size="large" type="primary" style="width: 100%" @click.prevent="handleRegister">
          <span v-if="!loading">注 册</span>
          <span v-else>注 册 中...</span>
        </el-button>
        <div style="float: right">
          <router-link class="link-type" :to="'/admin/login'">使用已有账户登录</router-link>
        </div>
      </el-form-item>
    </el-form>
    <!--  底部  -->
    <div class="el-register-footer">
      <span>Copyright © 2018-2023 qadmin All Rights Reserved.</span>
    </div>
  </div>
</template>

<script setup>
import { ElMessageBox } from 'element-plus'

import { getCodeImg, register } from '@/admin/libs/http_api.js'

const router = useRouter()
const { proxy } = getCurrentInstance()

const registerForm = ref({
  name: '',
  contactName: '',
  contactMobile: '',
  username: '',
  password: '',
  confirmPassword: '',
  code: '',
  uuid: '',
})

const equalToPassword = (rule, value, callback) => {
  if (registerForm.value.password !== value) {
    callback(new Error('两次输入的密码不一致'))
  } else {
    callback()
  }
}

// 联系手机选填：空值放行，仅在填写时校验格式（避免空串被 pattern 判错）
const validateMobile = (rule, value, callback) => {
  if (value && !/^1[3-9]\d{9}$/.test(value)) {
    callback(new Error('请输入正确的手机号'))
  } else {
    callback()
  }
}

const registerRules = {
  name: [
    { required: true, trigger: 'blur', message: '请输入租户名称' },
    { min: 2, max: 30, message: '租户名称长度必须介于 2 和 30 之间', trigger: 'blur' },
  ],
  contactMobile: [{ validator: validateMobile, trigger: 'blur' }],
  username: [
    { required: true, trigger: 'blur', message: '请输入您的账号' },
    { min: 2, max: 20, message: '用户账号长度必须介于 2 和 20 之间', trigger: 'blur' },
  ],
  password: [
    { required: true, trigger: 'blur', message: '请输入您的密码' },
    { min: 5, max: 20, message: '用户密码长度必须介于 5 和 20 之间', trigger: 'blur' },
  ],
  confirmPassword: [
    { required: true, trigger: 'blur', message: '请再次输入您的密码' },
    { required: true, validator: equalToPassword, trigger: 'blur' },
  ],
  code: [{ required: true, trigger: 'change', message: '请输入验证码' }],
}

const codeUrl = ref('')
const loading = ref(false)
// 默认不需要验证码，仅后端要求（失败达阈值）时 getCode 拉到 captchaEnabled=true 才显示
const captchaEnabled = ref(false)

function handleRegister() {
  proxy.$refs.registerRef.validate(async (valid) => {
    if (!valid) return
    loading.value = true
    const res = await register(registerForm.value)
    if (!res) {
      loading.value = false
      // 失败后重拉验证码状态：后端失败累计达阈值会要求验证码，这里同步开关并刷新图
      getCode()
      return
    }
    const username = registerForm.value.username
    ElMessageBox.alert("<font color='red'>恭喜你，您的账号 " + username + ' 注册成功！</font>', '系统提示', {
      dangerouslyUseHTMLString: true,
      type: 'success',
    })
      .then(() => {
        router.push('/admin/login')
      })
      .catch(() => {})
  })
}

async function getCode() {
  // 注册强制要验证码（防滥用）：带 scene=register 让后端无视失败次数强制下发
  const res = await getCodeImg('register')
  if (!res) {
    // 拉取失败兜底：按不需要验证码处理，避免请求失败时无条件显示验证码框
    captchaEnabled.value = false
    codeUrl.value = ''
    registerForm.value.uuid = ''
    return
  }
  // 信封差异：NestJS 平铺在顶层，Go/Rust 包在 data 里；统一取真正的载荷
  const body = res.data ?? res
  // 注册各后端均无条件校验验证码且 captchaImage 都会下发图：以"有 img+uuid"为显示依据，兼容三种信封并排除 200 非 JSON 故障
  captchaEnabled.value = !!(body.img && body.uuid)
  if (captchaEnabled.value) {
    codeUrl.value = normalizeCaptchaHtml(body.img)
    registerForm.value.uuid = body.uuid
  } else {
    // 不需要验证码：清掉残留图与 uuid
    codeUrl.value = ''
    registerForm.value.uuid = ''
  }
}

function normalizeCaptchaHtml(img) {
  if (!img) return ''
  const raw = String(img)
  return raw.includes('<svg') ? raw : `<img src="data:image/png;base64,${raw}" alt="captcha" />`
}

getCode()
</script>

<style lang="scss" scoped>
.register {
  display: flex;
  align-items: center;
  justify-content: center;
  height: 100%;
  padding: 16px;
  background-image: url('../assets/images/login-background.jpg');
  background-size: cover;
}

.title {
  margin: 0 auto 30px;
  color: #707070;
  text-align: center;
}

.register-form {
  width: 100%;
  max-width: 400px;
  padding: 25px 25px 5px;
  border-radius: 6px;
  background: #fff;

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

.register-tip {
  color: #bfbfbf;
  font-size: var(--admin-font-reference, 14px);
  text-align: center;
}

.register-code {
  width: 33%;
  height: 40px;
  float: right;

  img {
    vertical-align: middle;
    cursor: pointer;
  }
}

.el-register-footer {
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

.register-code-img {
  height: 40px;
  padding-left: 12px;
}
</style>
