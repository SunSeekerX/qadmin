export function finishUploadedBatch({ number, uploadList, fileList, listToString, emit, closeLoading }) {
  if (number.value > 0 && uploadList.value.length === number.value) {
    fileList.value = fileList.value.filter((f) => f.url !== undefined).concat(uploadList.value)
    uploadList.value = []
    number.value = 0
    emit('update:modelValue', listToString(fileList.value))
    closeLoading()
  }
}
