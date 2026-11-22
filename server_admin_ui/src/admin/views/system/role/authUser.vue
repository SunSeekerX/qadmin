<template>
  <div class="app-container" style="height: calc(100dvh - var(--admin-header-height) - 24px)">
    <RoleUsersPanel :key="route.params.roleId" :role-id="route.params.roleId" @close="close" />
  </div>
</template>

<script setup name="AuthUser">
import { useRoute } from 'vue-router'

import * as tab from '@/admin/libs/tab.js'
import RoleUsersPanel from './role_users_panel.vue'

const route = useRoute()
const close = () => tab.closeOpenPage({ path: '/admin/system/role' })
</script>
