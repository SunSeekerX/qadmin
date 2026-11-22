import { ADMIN_DISPLAY_DEFAULTS } from '@/admin/libs/display_defaults.js'
import { createDisplayPreferences } from '@/shared/libs/use_display_preferences.js'
import { SysKeys } from '@/shared/libs/storage/index.js'

const display = createDisplayPreferences(SysKeys.displayPreferences, ADMIN_DISPLAY_DEFAULTS)
export const useAdminDisplay = () => display
