<template>
  <div class="app-container" style="height: calc(100dvh - var(--admin-header-height) - 24px)">
    <UserRolesPanel :key="route.params.userId" :user-id="route.params.userId" @cancel="close" @saved="close" />
  </div>
</template>

<script setup name="AuthRole">
import { useRoute } from 'vue-router'

import * as tab from '@/admin/libs/tab.js'
import UserRolesPanel from './user_roles_panel.vue'

const route = useRoute()
const close = () => tab.closeOpenPage({ path: '/admin/system/user' })
</script>
