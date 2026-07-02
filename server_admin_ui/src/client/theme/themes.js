import { env } from '@/shared/libs/env.js'

// 所有主题定义（通过 VITE_SITE_THEMES 环境变量控制哪些对用户可见）
const allThemes = {
  celadon: {
    nameKey: 't_theme_celadon',
    morphology: {
      radiusSm: '10px', radius: '18px', radiusLg: '24px',
      shadowSm: '0 2px 8px rgba(0,0,0,0.06)',
      shadow: '0 4px 20px rgba(0,0,0,0.08), 0 0 40px rgba(168,216,220,0.06)',
      transition: '0.35s', borderWidth: '1px', borderStyle: 'solid',
      fontWeight: '500', blur: '20px',
    },
    light: {
      primary: '#7faaaf', secondary: '#5d8a8e', accent: '#a8d8dc',
      gradientStart: '#e8f3f4', gradientMid: '#d4eaec', gradientEnd: '#eef5f6',
      glassBg: 'rgba(255, 255, 255, 0.85)', glassBorder: 'rgba(127, 170, 175, 0.25)',
      glassShadow: '0 4px 24px rgba(127, 170, 175, 0.1)',
      noBlur: true,
      textPrimary: '#1a3a3c', textSecondary: '#5a8a8e',
      scrollbarTrack: 'transparent', scrollbarThumb: '#b8d4d6', scrollbarThumbHover: '#8ababe',
    },
    dark: {
      primary: '#9fcacd', secondary: '#7daaae', accent: '#c8f8fc',
      gradientStart: '#0e1e20', gradientEnd: '#142828',
      glassBg: 'rgba(20, 50, 55, 0.75)', glassBorder: 'rgba(159, 202, 205, 0.2)',
      glassShadow: '0 4px 24px rgba(0,0,0,0.25), 0 0 40px rgba(159,202,205,0.06)',
      textPrimary: 'rgba(220, 245, 248, 0.95)', textSecondary: 'rgba(180, 220, 225, 0.65)',
      scrollbarTrack: '#0e1e20', scrollbarThumb: 'rgba(159,202,205,0.25)', scrollbarThumbHover: 'rgba(159,202,205,0.4)',
    }
  },
  cinnabar: {
    nameKey: 't_theme_cinnabar',
    morphology: {
      radiusSm: '6px', radius: '10px', radiusLg: '14px',
      shadowSm: 'inset 0 2px 4px rgba(0,0,0,0.12), 0 1px 2px rgba(0,0,0,0.08)',
      shadow: 'inset 0 2px 6px rgba(0,0,0,0.1), 0 4px 16px rgba(0,0,0,0.08)',
      transition: '0.25s', borderWidth: '1.5px', borderStyle: 'solid',
      fontWeight: '500', blur: '16px',
    },
    light: {
      primary: '#c45a5a', secondary: '#8b3a3a', accent: '#e8a0a0',
      gradientStart: '#f2e8e4', gradientEnd: '#e8dbd5',
      glassBg: 'rgba(248, 240, 235, 0.92)', glassBorder: 'rgba(120, 40, 40, 0.35)',
      glassShadow: 'inset 0 2px 6px rgba(0,0,0,0.1), 0 2px 8px rgba(0,0,0,0.08), inset 0 -1px 0 rgba(255,255,255,0.4)',
      textPrimary: '#3a1515', textSecondary: '#8b5a4a',
      scrollbarTrack: '#ede3de', scrollbarThumb: '#c4a898', scrollbarThumbHover: '#9c7a6a',
    },
    dark: {
      primary: '#e47a7a', secondary: '#ab5a5a', accent: '#f8c0c0',
      gradientStart: '#1a0a08', gradientEnd: '#0e0505',
      glassBg: 'rgba(45, 20, 18, 0.88)', glassBorder: 'rgba(180, 80, 60, 0.4)',
      glassShadow: 'inset 0 2px 8px rgba(0,0,0,0.2), 0 4px 16px rgba(0,0,0,0.25), inset 0 -1px 0 rgba(255,200,200,0.05)',
      textPrimary: 'rgba(240, 220, 210, 0.95)', textSecondary: 'rgba(200, 160, 140, 0.7)',
      scrollbarTrack: '#1a0a08', scrollbarThumb: 'rgba(200,160,140,0.25)', scrollbarThumbHover: 'rgba(200,160,140,0.4)',
    }
  },
  jade: {
    nameKey: 't_theme_ink',
    morphology: {
      radiusSm: '4px', radius: '8px', radiusLg: '12px',
      shadowSm: '0 1px 6px rgba(126,176,140,0.1), 0 1px 3px rgba(0,0,0,0.05)',
      shadow: 'inset 0 2px 16px rgba(126,176,140,0.08), 0 4px 20px rgba(0,0,0,0.06)',
      transition: '0.3s', borderWidth: '0px', borderStyle: 'none',
      fontWeight: '500', blur: '24px',
    },
    light: {
      primary: '#4a7c59', secondary: '#2d5a3d', accent: '#7eb08c',
      gradientStart: '#2a5538', gradientMid: '#1f4a30', gradientEnd: '#2a5538',
      glassBg: 'rgba(240, 255, 245, 0.18)', glassBorder: 'rgba(126, 176, 140, 0)',
      glassShadow: 'inset 0 0 30px rgba(126,176,140,0.08), 0 4px 24px rgba(0,0,0,0.06)',
      textPrimary: '#ffffff', textSecondary: 'rgba(220, 255, 235, 0.7)',
    },
    dark: {
      primary: '#6a9c79', secondary: '#4d7a5d', accent: '#9ed0ac',
      gradientStart: '#0a1a0e', gradientMid: '#071208', gradientEnd: '#0a1a0e',
      glassBg: 'rgba(10, 30, 18, 0.45)', glassBorder: 'rgba(106, 156, 121, 0)',
      glassShadow: 'inset 0 0 40px rgba(106,156,121,0.06), 0 4px 28px rgba(0,0,0,0.2)',
      textPrimary: 'rgba(255, 255, 255, 0.95)', textSecondary: 'rgba(220, 255, 235, 0.55)',
    }
  },
  indigo: {
    nameKey: 't_theme_navy',
    morphology: {
      radiusSm: '6px', radius: '12px', radiusLg: '16px',
      shadowSm: '0 2px 10px rgba(58,90,140,0.06)',
      shadow: '0 6px 24px rgba(58,90,140,0.06), 0 2px 8px rgba(0,0,0,0.04)',
      transition: '0.3s', borderWidth: '1px', borderStyle: 'dashed',
      fontWeight: '500', blur: '18px',
    },
    light: {
      primary: '#3a5a8c', secondary: '#2a4066', accent: '#6a8ab8',
      gradientStart: '#f8f5f0', gradientMid: '#f0ece4', gradientEnd: '#f8f5f0',
      glassBg: 'rgba(255, 253, 248, 0.9)', glassBorder: 'rgba(60, 90, 140, 0.2)',
      glassShadow: '0 4px 20px rgba(58, 90, 140, 0.06)',
      noBlur: true,
      textPrimary: '#1a2a44', textSecondary: '#5a6a8c',
      scrollbarTrack: 'transparent', scrollbarThumb: '#c0c8d8', scrollbarThumbHover: '#8a9abc',
    },
    dark: {
      primary: '#5a7aac', secondary: '#4a6086', accent: '#8aaad8',
      gradientStart: '#0a0a1a', gradientEnd: '#080818',
      glassBg: 'rgba(20, 20, 45, 0.82)', glassBorder: 'rgba(90, 122, 172, 0.25)',
      glassShadow: '0 8px 32px rgba(0,0,0,0.25), 0 2px 10px rgba(90,122,172,0.06)',
      textPrimary: 'rgba(240, 245, 255, 0.95)', textSecondary: 'rgba(180, 200, 235, 0.65)',
      scrollbarTrack: '#0a0a1a', scrollbarThumb: 'rgba(90,122,172,0.3)', scrollbarThumbHover: 'rgba(90,122,172,0.5)',
    }
  },
  amber: {
    nameKey: 't_theme_amber',
    morphology: {
      radiusSm: '8px', radius: '16px', radiusLg: '22px',
      shadowSm: '0 2px 8px rgba(196,154,58,0.08), 0 4px 16px rgba(0,0,0,0.05)',
      shadow: '0 4px 12px rgba(196,154,58,0.06), 0 8px 32px rgba(0,0,0,0.08)',
      transition: '0.35s', borderWidth: '1.5px', borderStyle: 'solid',
      fontWeight: '500', blur: '22px',
    },
    light: {
      primary: '#c49a3a', secondary: '#8b6914', accent: '#e8c86a',
      gradientStart: '#f8f0e0', gradientMid: '#f0e4cc', gradientEnd: '#f8eedd',
      glassBg: 'rgba(255, 250, 235, 0.88)', glassBorder: 'rgba(180, 140, 40, 0.3)',
      glassShadow: '0 4px 20px rgba(160, 120, 30, 0.08), inset 0 0 20px rgba(255, 240, 180, 0.05)',
      textPrimary: '#3a2a08', textSecondary: '#8b7030',
      scrollbarTrack: 'transparent', scrollbarThumb: '#d4c090', scrollbarThumbHover: '#b8a060',
    },
    dark: {
      primary: '#e4ba5a', secondary: '#ab8934', accent: '#f8e88a',
      gradientStart: '#1a1508', gradientMid: '#12100a', gradientEnd: '#100e04',
      glassBg: 'rgba(40, 35, 15, 0.82)', glassBorder: 'rgba(200, 160, 50, 0.3)',
      glassShadow: '0 4px 16px rgba(196,154,58,0.06), 0 12px 48px rgba(0,0,0,0.25)',
      textPrimary: 'rgba(255, 245, 210, 0.95)', textSecondary: 'rgba(220, 190, 120, 0.7)',
      scrollbarTrack: '#1a1508', scrollbarThumb: 'rgba(220,190,120,0.25)', scrollbarThumbHover: 'rgba(220,190,120,0.4)',
    }
  },
  rouge: {
    nameKey: 't_theme_rouge',
    morphology: {
      radiusSm: '10px', radius: '20px', radiusLg: '28px',
      shadowSm: '0 1px 4px rgba(0,0,0,0.03)',
      shadow: '0 2px 12px rgba(0,0,0,0.04)',
      transition: '0.4s', borderWidth: '0.5px', borderStyle: 'solid',
      fontWeight: '500', blur: '24px',
    },
    light: {
      primary: '#b85a6a', secondary: '#8a3a4a', accent: '#e8a0b0',
      gradientStart: '#fdf2f4', gradientMid: '#fce8ec', gradientEnd: '#fef4f6',
      glassBg: 'rgba(255, 252, 254, 0.75)', glassBorder: 'rgba(220, 170, 185, 0.15)',
      glassShadow: '0 2px 16px rgba(184, 90, 106, 0.05)',
      textPrimary: '#4a2030', textSecondary: '#9a6a7a',
      scrollbarTrack: 'transparent', scrollbarThumb: '#e8c0cc', scrollbarThumbHover: '#d4a0b0',
    },
    dark: {
      primary: '#d87a8a', secondary: '#aa5a6a', accent: '#f8c0d0',
      gradientStart: '#1a0e14', gradientMid: '#150b10', gradientEnd: '#120810',
      glassBg: 'rgba(35, 18, 25, 0.6)', glassBorder: 'rgba(200, 140, 160, 0.12)',
      glassShadow: '0 2px 20px rgba(0, 0, 0, 0.1)',
      textPrimary: 'rgba(255, 240, 245, 0.95)', textSecondary: 'rgba(230, 180, 200, 0.6)',
      scrollbarTrack: '#1a0e14', scrollbarThumb: 'rgba(200,140,160,0.25)', scrollbarThumbHover: 'rgba(200,140,160,0.4)',
    }
  },
  // ========== 移植主题 ==========
  smartisan: {
    nameKey: 't_theme_smartisan',
    morphology: {
      radiusSm: '3px', radius: '5px', radiusLg: '10px',
      shadowSm: '0 1px 2px rgba(0,0,0,0.1), inset 0 1px 0 rgba(255,255,255,0.15)',
      shadow: '0 1px 3px rgba(0,0,0,0.12), 0 2px 6px rgba(0,0,0,0.08)',
      transition: '0.2s', borderWidth: '1px', borderStyle: 'solid',
      fontWeight: '500', blur: '12px',
    },
    light: {
      primary: '#C0392B', secondary: '#A93226', accent: '#E74C3C',
      gradientStart: '#E8E0D8', gradientEnd: '#D4C9BE',
      glassBg: 'rgba(245, 240, 235, 0.88)', glassBorder: 'rgba(196, 185, 174, 0.6)',
      glassShadow: '0 1px 3px rgba(0,0,0,0.12), inset 0 1px 0 rgba(255,255,255,0.5)',
      textPrimary: '#2C2016', textSecondary: '#6B5B4F',
      scrollbarTrack: '#EDE7E0', scrollbarThumb: '#C4B9AE', scrollbarThumbHover: '#9C8E82',
    },
    dark: {
      primary: '#E74C3C', secondary: '#F06A5E', accent: '#FF6B6B',
      gradientStart: '#1A1410', gradientEnd: '#0E0A06',
      glassBg: 'rgba(44, 32, 22, 0.80)', glassBorder: 'rgba(68, 56, 40, 0.5)',
      glassShadow: '0 2px 6px rgba(0,0,0,0.2), inset 0 1px 0 rgba(255,255,255,0.03)',
      textPrimary: 'rgba(212, 201, 190, 0.95)', textSecondary: 'rgba(156, 142, 130, 0.8)',
      scrollbarTrack: '#2C2016', scrollbarThumb: 'rgba(156,142,130,0.3)', scrollbarThumbHover: 'rgba(156,142,130,0.5)',
    }
  },
  macos: {
    nameKey: 't_theme_macos',
    morphology: {
      radiusSm: '6px', radius: '14px', radiusLg: '18px',
      shadowSm: '0 1px 3px rgba(0,0,0,0.04), 0 1px 1px rgba(0,0,0,0.02)',
      shadow: '0 2px 8px rgba(0,0,0,0.06), 0 0 1px rgba(0,0,0,0.08)',
      transition: '0.25s', borderWidth: '0px', borderStyle: 'none',
      fontWeight: '500', blur: '30px',
    },
    light: {
      primary: '#007AFF', secondary: '#0066D6', accent: '#3B82F6',
      gradientStart: '#F5F5F7', gradientMid: '#E8E8ED', gradientEnd: '#F5F5F7',
      glassBg: 'rgba(255, 255, 255, 0.72)', glassBorder: 'rgba(0, 0, 0, 0.06)',
      glassShadow: '0 2px 8px rgba(0,0,0,0.06), 0 0 1px rgba(0,0,0,0.08)',
      textPrimary: '#1D1D1F', textSecondary: '#86868B',
      tabActiveBg: 'rgba(0, 122, 255, 0.1)', tabActiveColor: '#007AFF', tabActiveShadow: '0 1px 3px rgba(0,0,0,0.08)',
      scrollbarTrack: 'transparent', scrollbarThumb: 'rgba(0,0,0,0.12)', scrollbarThumbHover: 'rgba(0,0,0,0.2)',
    },
    dark: {
      primary: '#0A84FF', secondary: '#409CFF', accent: '#60A5FA',
      gradientStart: '#161616', gradientMid: '#1C1C1E', gradientEnd: '#161616',
      glassBg: 'rgba(28, 28, 30, 0.72)', glassBorder: 'rgba(255, 255, 255, 0.08)',
      glassShadow: '0 2px 8px rgba(0,0,0,0.25), 0 0 1px rgba(255,255,255,0.06)',
      textPrimary: '#F5F5F7', textSecondary: '#98989D',
      tabActiveBg: 'rgba(10, 132, 255, 0.25)', tabActiveColor: '#409CFF', tabActiveShadow: '0 1px 4px rgba(0,0,0,0.2)',
      scrollbarTrack: 'transparent', scrollbarThumb: 'rgba(255,255,255,0.15)', scrollbarThumbHover: 'rgba(255,255,255,0.25)',
    }
  },
  azure: {
    nameKey: 't_theme_sky',
    morphology: {
      radiusSm: '8px', radius: '14px', radiusLg: '20px',
      shadowSm: '0 1px 3px rgba(0,0,0,0.06)',
      shadow: '0 4px 24px rgba(37,99,235,0.08)',
      transition: '0.25s', borderWidth: '1px', borderStyle: 'solid',
      fontWeight: '500', blur: '0px',
    },
    light: {
      primary: '#2563eb', secondary: '#1d4ed8', accent: '#3b82f6',
      gradientStart: '#f0f9ff', gradientMid: '#e0f2fe', gradientEnd: '#f8fafc',
      glassBg: 'rgba(255, 255, 255, 0.85)', glassBorder: 'rgba(37, 99, 235, 0.2)',
      glassShadow: '0 4px 24px rgba(37, 99, 235, 0.08)',
      noBlur: true,
      textPrimary: '#1e3a5f', textSecondary: '#64748b',
      tabActiveBg: 'white', tabActiveColor: '#2563eb', tabActiveShadow: '0 2px 8px rgba(37, 99, 235, 0.15)',
      scrollbarTrack: 'transparent', scrollbarThumb: '#cbd5e1', scrollbarThumbHover: '#94a3b8',
    },
    dark: {
      primary: '#3b82f6', secondary: '#2563eb', accent: '#60a5fa',
      gradientStart: '#1a1a2e', gradientMid: '#16213e', gradientEnd: '#0f3460',
      glassBg: 'rgba(30, 30, 40, 0.65)', glassBorder: 'rgba(255, 255, 255, 0.1)',
      glassShadow: '0 8px 32px rgba(0, 0, 0, 0.3), inset 0 1px 0 rgba(255, 255, 255, 0.1)',
      textPrimary: 'rgba(255, 255, 255, 0.95)', textSecondary: 'rgba(255, 255, 255, 0.6)',
      tabActiveBg: '#2563eb', tabActiveColor: 'white', tabActiveShadow: '0 2px 8px rgba(37, 99, 235, 0.4)',
      scrollbarTrack: '#1f2937', scrollbarThumb: '#4b5563', scrollbarThumbHover: '#6b7280',
    }
  },
  // ========== 港风专属主题（仅 HK 站可见）==========
  neonHK: {
    nameKey: 't_theme_neon_hk',
    morphology: {
      radiusSm: '8px', radius: '16px', radiusLg: '24px',
      shadowSm: '0 2px 8px rgba(200,56,90,0.08)',
      shadow: '0 8px 32px rgba(230,57,80,0.12)',
      transition: '0.3s', borderWidth: '1px', borderStyle: 'solid',
      fontWeight: '500', blur: '20px',
    },
    light: {
      // 港风日间：暖白底 + 朱红主色
      primary: '#c8385a', secondary: '#8b1a3a', accent: '#e8637a',
      gradientStart: '#fdf4f6', gradientMid: '#fce8ed', gradientEnd: '#fff5f7',
      glassBg: 'rgba(255, 255, 255, 0.88)', glassBorder: 'rgba(200, 56, 90, 0.18)',
      glassShadow: '0 4px 24px rgba(200, 56, 90, 0.08)',
      noBlur: true,
      textPrimary: '#3a0d1a', textSecondary: '#8b5060',
      tabActiveBg: 'white', tabActiveColor: '#c8385a', tabActiveShadow: '0 2px 8px rgba(200, 56, 90, 0.18)',
      scrollbarTrack: 'transparent', scrollbarThumb: '#f0b8c4', scrollbarThumbHover: '#e8849a',
    },
    dark: {
      // 港风夜间：深蓝黑底 + 霓虹粉红
      primary: '#e63950', secondary: '#c01838', accent: '#ff6b81',
      gradientStart: '#08060f', gradientMid: '#110d1e', gradientEnd: '#0d0a18',
      glassBg: 'rgba(12, 8, 22, 0.80)', glassBorder: 'rgba(230, 57, 80, 0.22)',
      glassShadow: '0 8px 32px rgba(230, 57, 80, 0.12)',
      textPrimary: 'rgba(255, 240, 244, 0.95)', textSecondary: 'rgba(255, 180, 195, 0.65)',
      tabActiveBg: 'rgba(230, 57, 80, 0.28)', tabActiveColor: '#ff8fa0', tabActiveShadow: '0 2px 10px rgba(230, 57, 80, 0.35)',
      scrollbarTrack: '#0d0a18', scrollbarThumb: '#4a1a25', scrollbarThumbHover: '#6a2535',
    }
  },
}

// 站点专属主题，必须在 VITE_SITE_THEMES 中明确列出才可见
const SITE_EXCLUSIVE_THEMES = new Set(['neonHK'])

// 通过 VITE_SITE_THEMES 过滤可见主题：
// - 设置了列表 → 只显示列表中的主题
// - 未设置 → 显示全部，但排除站点专属主题
const siteThemesEnv = env.siteThemes
const allowedKeys = siteThemesEnv ? siteThemesEnv.split(',').map(s => s.trim()) : null
const filteredThemes = allowedKeys
  ? Object.fromEntries(Object.entries(allThemes).filter(([k]) => allowedKeys.includes(k)))
  : Object.fromEntries(Object.entries(allThemes).filter(([k]) => !SITE_EXCLUSIVE_THEMES.has(k)))
// 过滤后为空（配置全写错）则回退到排除专属主题的全集，避免崩溃
const defaultThemes = Object.fromEntries(Object.entries(allThemes).filter(([k]) => !SITE_EXCLUSIVE_THEMES.has(k)))
export const themes = Object.keys(filteredThemes).length ? filteredThemes : defaultThemes

// 默认主题：必须在过滤后的 themes 中存在，否则取第一个
const envDefault = env.siteDefaultTheme
export const defaultTheme = (envDefault && themes[envDefault]) ? envDefault : (themes.azure ? 'azure' : Object.keys(themes)[0])
