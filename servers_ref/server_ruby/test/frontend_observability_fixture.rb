# Native isolated HTTP/ActiveRecord/Redis/CH harness. Only login identity is substituted.
raise 'Refusing non-fixture database' unless ENV.fetch('DB_DATABASE','').start_with?('frontend_fixture_')
require 'active_record'
require 'active_record/railtie'
require 'action_controller/railtie'
require 'webrick'
require 'rack/mock'
require_relative '../app/lib/env'
require_relative '../app/lib/api_exception'
require_relative '../app/lib/redis_keys'
require_relative '../app/lib/redis_conn'
require_relative '../app/lib/tenant_context'
require_relative '../app/lib/i18n_catalog'
require_relative '../app/lib/authz'
require_relative '../app/lib/api_log_capture'
require_relative '../app/lib/frontend_observability'
require_relative '../app/lib/frontend_observability_middleware'
require_relative '../app/lib/frontend_observability_worker'
require_relative '../app/models/application_record'
require_relative '../app/models/mon_frontend_config'
require_relative '../app/models/mon_frontend_alert'
require_relative '../app/services/frontend_observability_service'
require_relative '../app/controllers/application_controller'
require_relative '../app/controllers/frontend_observability_controller'
ENV['API_GLOBAL_PREFIX']=''
ENV['API_ACCESS_LOG_ENABLE']='false'
ActiveRecord::Base.establish_connection(adapter:'mysql2',host:ENV.fetch('DB_HOST'),port:ENV.fetch('DB_PORT').to_i,username:ENV.fetch('DB_USER'),password:ENV.fetch('DB_PASSWORD'),database:ENV.fetch('DB_DATABASE'),encoding:'utf8mb4')
class FrontendFixtureController < FrontendObservabilityController
  def authenticate!
    token=request.headers['Authorization'].to_s.delete_prefix('Bearer ')
    roles={'fixture-admin'=>[42,0,['*:*:*']],'fixture-read'=>[43,0,['monitor:frontend:list']],'fixture-none'=>[44,0,[]],'fixture-tenant'=>[45,9,['*:*:*']]}
    value=roles[token];raise ApiException.new('unauthorized',401) unless value
    @current_user_id,@tenant_id=value
  end
end
class FrontendFixtureApplication < Rails::Application
  config.load_defaults 7.1
  config.eager_load=false
  config.secret_key_base='frontend-fixture-only'
  config.hosts.clear
  config.api_only=true
  config.logger=Logger.new($stderr)
end
app=FrontendFixtureApplication.initialize!
app.routes.draw do
  post '/monitor/frontend/events',to:'frontend_fixture#ingest'
  get '/monitor/frontend/events',to:'frontend_fixture#events'
  get '/monitor/frontend/config',to:'frontend_fixture#get_config'
  put '/monitor/frontend/config',to:'frontend_fixture#save_config'
  get '/monitor/frontend/summary',to:'frontend_fixture#summary'
  get '/monitor/frontend/alerts',to:'frontend_fixture#alerts'
end
handler=FrontendObservabilityMiddleware.new(app)
server=WEBrick::HTTPServer.new(Port:ENV.fetch('FRONTEND_FIXTURE_PORT').to_i,BindAddress:'127.0.0.1',AccessLog:[],Logger:WEBrick::Log.new($stderr,WEBrick::Log::WARN))
WEBrick::HTTPServlet::ProcHandler.class_eval { alias_method :do_PUT, :do_POST; alias_method :do_OPTIONS, :do_GET }
server.mount_proc('/') do |req,res|
  begin
    if req.path=='/fixture/maintain'
      raise ApiException.new('unauthorized',403) unless req['authorization']=='Bearer fixture-admin'
      FrontendObservabilityService.maintain;res['Content-Type']='application/json';res.body=JSON.generate(code:200,data:{maintained:true});next
    end
    env=Rack::MockRequest.env_for(req.request_uri.to_s,method:req.request_method,input:req.body.to_s)
    req.header.each{|k,v|env[k=='content-type' ? 'CONTENT_TYPE' : k=='content-length' ? 'CONTENT_LENGTH' : 'HTTP_'+k.upcase.tr('-','_')]=v.join(',')};env['REMOTE_ADDR']='127.0.0.1'
    status,headers,body=handler.call(env);res.status=status;headers.each{|k,v|res[k]=v};res.body='';body.each{|part|res.body<<part};body.close if body.respond_to?(:close)
  rescue StandardError=>e
    warn e.full_message;res.status=500;res['Content-Type']='application/json';res.body=JSON.generate(code:500,msg:e.message)
  end
end
FrontendObservabilityWorker.start
trap('INT'){server.shutdown};trap('TERM'){server.shutdown}
begin;server.start;ensure;FrontendObservabilityWorker.stop;end
