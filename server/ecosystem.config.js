module.exports = {
  apps: [
    {
      name: 'qadmin_server',
      script: 'dist/main.js',
      watch: false,
      min_uptime: '60s',
      max_restarts: 3,
      time: true,
      error_file: './data/logs/err.log',
      out_file: './data/logs/app.log',

      env: {
        NODE_ENV: 'development',
        APP_ENV: 'development',
        TZ: 'UTC',
      },

      env_production: {
        NODE_ENV: 'production',
        APP_ENV: 'production',
        TZ: 'UTC',
      },
    },
  ],
}
