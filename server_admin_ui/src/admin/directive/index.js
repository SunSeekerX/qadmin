import copyText from './common/copyText.js'

export default function directive(app) {
  app.directive('copyText', copyText)
}
