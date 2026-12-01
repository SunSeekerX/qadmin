<template>
  <div class="app-container h-[calc(100dvh_-_var(--admin-header-height))] min-h-0 flex flex-col">
    <RoleUsersPanel :key="route.params.roleId" :role-id="route.params.roleId" class="flex-1 min-h-0" @close="close" />
  </div>
</template>

<script setup name="AuthUser">
import { useRoute } from 'vue-router'

import * as tab from '@/admin/libs/tab.js'
import RoleUsersPanel from './role_users_panel.vue'

const route = useRoute()
const close = () => tab.closeOpenPage({ path: '/admin/system/role' })
</script>
