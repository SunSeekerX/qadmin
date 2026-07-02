<template>
  <div class="app-container">
    <div class="flex flex-col lg:flex-row gap-4">
      <!-- 左侧：头像 + 账号信息 -->
      <el-card class="w-full lg:w-[320px] lg:shrink-0">
        <div class="flex flex-col items-center pb-2">
          <userAvatar />
          <div class="mt-2 text-base font-medium">{{ state.user.nickName }}</div>
        </div>

        <el-divider content-position="left">账号信息</el-divider>
        <ul>
          <li
            class="flex items-center justify-between border-b border-[var(--el-border-color-lighter)] py-2.5 text-sm last:border-0"
          >
            <span class="flex items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:user" />用户名称
            </span>
            <span>{{ state.user.userName }}</span>
          </li>
          <li
            class="flex items-center justify-between border-b border-[var(--el-border-color-lighter)] py-2.5 text-sm last:border-0"
          >
            <span class="flex items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:network" />所属部门
            </span>
            <span v-if="state.user.dept">{{ state.user.dept.deptName }} / {{ state.postGroup }}</span>
          </li>
          <li
            class="flex items-center justify-between border-b border-[var(--el-border-color-lighter)] py-2.5 text-sm last:border-0"
          >
            <span class="flex items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:users" />所属角色
            </span>
            <span>{{ state.roleGroup }}</span>
          </li>
          <li
            class="flex items-center justify-between border-b border-[var(--el-border-color-lighter)] py-2.5 text-sm last:border-0"
          >
            <span class="flex items-center gap-2 text-[var(--el-text-color-secondary)]">
              <Icon icon="lucide:calendar" />创建日期
            </span>
            <span>{{ formatDateTime(state.user.createTime) }}</span>
          </li>
        </ul>
      </el-card>

      <!-- 右侧：基本资料 + 修改密码 -->
      <el-card class="w-full lg:flex-1">
        <el-divider content-position="left">基本资料</el-divider>
        <userInfo :user="state.user" />

        <el-divider content-position="left">修改密码</el-divider>
        <resetPwd />
      </el-card>
    </div>
  </div>
</template>

<script setup name="Profile">
import { getUserProfile } from '@/admin/libs/http_api.js'
import { formatDateTime } from '@/shared/libs/lib.js'

import userAvatar from './userAvatar.vue'
import userInfo from './userInfo.vue'
import resetPwd from './resetPwd.vue'

const state = reactive({
  user: {},
  roleGroup: '',
  postGroup: '',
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
