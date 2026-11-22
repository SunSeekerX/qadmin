# Per-process worker; the shared lease/committed revisions coordinate all language backends.
Rails.application.config.after_initialize do
  if (defined?(::Puma)||ENV['RUN_WORKER_REGISTRY']=='true') && !Env.disable_cron?
    FrontendObservabilityWorker.start
    at_exit { FrontendObservabilityWorker.stop }
  end
end
