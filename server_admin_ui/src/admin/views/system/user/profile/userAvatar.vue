<template>
  <div class="user-info-head" @click="editCropper">
    <img :src="options.img" title="点击上传头像" alt="用户头像" class="img-circle img-lg object-cover" />
    <el-dialog
      :title="title"
      v-model="open"
      width="min(760px, calc(100vw - 24px))"
      align-center
      append-to-body
      :close-on-click-modal="false"
      :close-on-press-escape="!uploading"
      :show-close="!uploading"
      @opened="modalOpened"
      @close="closeDialog"
    >
      <div class="grid grid-cols-1 md:grid-cols-2 gap-4 items-center">
        <div class="h-[340px] w-full overflow-hidden rounded-lg border border-solid border-[var(--el-border-color-lighter)]">
          <vue-cropper
            v-if="visible"
            ref="cropper"
            :img="options.img"
            :info="true"
            :autoCrop="options.autoCrop"
            :autoCropWidth="options.autoCropWidth"
            :autoCropHeight="options.autoCropHeight"
            :fixedBox="options.fixedBox"
            :outputType="options.outputType"
            @realTime="realTime"
          />
        </div>
        <div class="flex h-[240px] md:h-[340px] items-center justify-center rounded-lg bg-[var(--el-fill-color-lighter)]">
          <div class="h-[200px] w-[200px] overflow-hidden rounded-full border border-solid border-[var(--el-border-color)] shadow-sm">
            <img :src="options.previews.url" :style="options.previews.img" alt="头像预览" />
          </div>
        </div>
      </div>
      <template #footer>
        <div class="flex w-full flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0">
          <el-upload action="#" :http-request="requestUpload" :show-file-list="false" :before-upload="beforeUpload">
            <el-button icon="Upload">选择图片</el-button>
          </el-upload>
          <el-button icon="Plus" @click="changeScale(1)">放大</el-button>
          <el-button icon="Minus" @click="changeScale(-1)">缩小</el-button>
          <el-button icon="RefreshLeft" @click="rotateLeft">左旋</el-button>
          <el-button icon="RefreshRight" @click="rotateRight">右旋</el-button>
          <el-button type="primary" class="ml-auto" :loading="uploading" @click="uploadImg">保存头像</el-button>
        </div>
      </template>
    </el-dialog>
  </div>
</template>

<script setup>
import 'vue-cropper/dist/index.css'
import { VueCropper } from 'vue-cropper'

import { uploadAvatar } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import { isExternal } from '@/admin/libs/validate.js'
import useUserStore from '@/admin/store/modules/user.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'

const userStore = useUserStore()
const { proxy } = getCurrentInstance()

const open = ref(false)
const visible = ref(false)
const uploading = ref(false)
const title = ref('修改头像')

const options = reactive({
  img: userStore.avatar,
  autoCrop: true,
  autoCropWidth: 200,
  autoCropHeight: 200,
  fixedBox: true,
  outputType: 'png',
  previews: {},
})

const resolveAssetUrl = (url) => {
  if (!url) return url
  return url.startsWith('/upload/') || isExternal(url) ? url : getBaseApi() + url
}

const editCropper = () => {
  open.value = true
}

const modalOpened = () => {
  visible.value = true
}

const requestUpload = () => {}

const rotateLeft = () => {
  proxy.$refs.cropper?.rotateLeft()
}

const rotateRight = () => {
  proxy.$refs.cropper?.rotateRight()
}

const changeScale = (num) => {
  proxy.$refs.cropper?.changeScale(num || 1)
}

const beforeUpload = (file) => {
  if (file.type.indexOf('image/') === -1) {
    modal.msgError('文件格式错误，请上传图片类型，如 JPG、PNG 后缀的文件。')
    return false
  }
  const reader = new FileReader()
  reader.readAsDataURL(file)
  reader.onload = () => {
    options.img = reader.result
  }
  return false
}

const uploadImg = () => {
  if (uploading.value || !proxy.$refs.cropper) return
  uploading.value = true
  proxy.$refs.cropper.getCropBlob(async (data) => {
    try {
      const formData = new FormData()
      // 裁剪结果是无名 Blob，补带正确后缀的文件名：否则后端扩展名白名单会拒、落盘也无后缀
      const ext = data.type?.split('/')[1] || 'png'
      formData.append('avatarfile', data, `avatar.${ext}`)
      const response = await uploadAvatar(formData)
      if (!response) return
      open.value = false
      options.img = resolveAssetUrl(response.data.imgUrl)
      userStore.avatar = options.img
      modal.msgSuccess('修改成功')
      visible.value = false
    } finally {
      uploading.value = false
    }
  })
}

const realTime = (data) => {
  options.previews = data
}

const closeDialog = () => {
  options.img = userStore.avatar
  visible.value = false
}
</script>

<style lang="scss" scoped>
.user-info-head {
  display: inline-block;
  position: relative;
  height: 120px;
}

.user-info-head:hover::after {
  content: '+';
  position: absolute;
  border-radius: 50%;
  background: rgb(0 0 0 / 50%);
  color: #eee;
  font-size: 24px;
  text-align: center;
  line-height: 120px;
  cursor: pointer;
  inset: 0;
}
</style>
