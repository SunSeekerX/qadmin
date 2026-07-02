<template>
  <div v-if="!swaggerUrl" class="flex items-center justify-center h-full text-gray-500 text-[16px]">
    当前后端不支持 Swagger
  </div>
  <i-frame v-else v-model:src="swaggerUrl"></i-frame>
</template>

<script setup>
import iFrame from '@/admin/components/iFrame/index.vue'
import { getSwaggerUrl } from '@/shared/libs/backend_config.js'

const swaggerUrl = computed(() => getSwaggerUrl())
</script>
