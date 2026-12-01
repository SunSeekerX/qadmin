<template>
  <div class="app-container h-[calc(100dvh_-_var(--admin-header-height))] min-h-0 flex flex-col">
    <UserRolesPanel :key="route.params.userId" :user-id="route.params.userId" class="flex-1 min-h-0" @cancel="close" @saved="close" />
  </div>
</template>

<script setup name="AuthRole">
import { useRoute } from 'vue-router'

import * as tab from '@/admin/libs/tab.js'
import UserRolesPanel from './user_roles_panel.vue'

const route = useRoute()
const close = () => tab.closeOpenPage({ path: '/admin/system/user' })
</script>
