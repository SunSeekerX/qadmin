<template>
  <div class="app-container">
    <div class="flex flex-col lg:flex-row gap-4 items-start">
      <!-- 左侧：头像 + 账号信息 -->
      <el-card class="w-full lg:w-[340px] lg:shrink-0">
        <div class="flex flex-col items-center pb-2">
          <userAvatar />
          <div class="mt-2.5 text-lg font-medium text-[var(--el-text-color-primary)]">{{ state.user.nickName || state.user.userName }}</div>
        </div>

        <el-divider content-position="left">账号信息</el-divider>
        <ul class="m-0 list-none p-0">
          <li class="flex items-center justify-between gap-3 border-0 border-b border-solid border-[var(--el-border-color-lighter)] py-2.5 last:border-b-0">
            <span class="flex shrink-0 items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:user" />用户名称
            </span>
            <CopyText :value="state.user.userName" class="font-mono" />
          </li>
          <li class="flex items-center justify-between gap-3 border-0 border-b border-solid border-[var(--el-border-color-lighter)] py-2.5 last:border-b-0">
            <span class="flex shrink-0 items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:network" />所属部门
            </span>
            <CopyText :value="deptPostDisplay" placeholder="未分配" />
          </li>
          <li class="flex items-center justify-between gap-3 border-0 border-b border-solid border-[var(--el-border-color-lighter)] py-2.5 last:border-b-0">
            <span class="flex shrink-0 items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:users" />所属角色
            </span>
            <CopyText :value="state.roleGroup" placeholder="未分配" />
          </li>
          <li class="flex items-center justify-between gap-3 border-0 border-b border-solid border-[var(--el-border-color-lighter)] py-2.5 last:border-b-0">
            <span class="flex shrink-0 items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:calendar" />创建日期
            </span>
            <CopyText :value="state.user.createTime ? formatDateTime(state.user.createTime) : ''" :copy-value="state.user.createTime" nowrap class="font-mono tabular-nums" />
          </li>
        </ul>
      </el-card>

      <!-- 右侧：基本资料 + 修改密码 -->
      <el-card class="w-full lg:flex-1 min-w-0">
        <el-divider content-position="left">基本资料</el-divider>
        <userInfo :user="state.user" />

        <el-divider content-position="left">修改密码</el-divider>
        <resetPwd />
      </el-card>
    </div>
  </div>
</template>

<script setup name="Profile">
import CopyText from '@/admin/components/CopyText/index.vue'
import { getUserProfile } from '@/admin/libs/http_api.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import resetPwd from './resetPwd.vue'
import userAvatar from './userAvatar.vue'
import userInfo from './userInfo.vue'

const state = reactive({
  user: {},
  roleGroup: '',
  postGroup: '',
})

const deptPostDisplay = computed(() => {
  const deptName = state.user.dept?.deptName || ''
  if (deptName && state.postGroup) return `${deptName} / ${state.postGroup}`
  return deptName || state.postGroup
})

const getUser = async () => {
  const response = await getUserProfile()
  if (!response) return
  // 边界防御：切换到 profile 返回体缺 user 字段的后端时兜底空对象，避免模板读 nickName 白屏
  state.user = response.data.user || {}
  state.roleGroup = response.data.roleGroup || ''
  state.postGroup = response.data.postGroup || ''
}

getUser()
</script>
