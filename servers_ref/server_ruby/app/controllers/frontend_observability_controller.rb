class FrontendObservabilityController < ApplicationController
  before_action :authenticate!, except: %i[ingest preflight]
  before_action :platform!, except: %i[ingest preflight]
  def platform!
    raise ApiException.new('仅平台管理员可操作',403) unless @tenant_id==0
    require_permissions!(action_name=='save_config' ? 'monitor:frontend:edit' : 'monitor:frontend:list')
    Thread.current[TenantContext::KEY]={tenant_id:0,ignore:true}
  end
  def ingest
    render_data(FrontendObservabilityService.ingest(telemetry_body,request.headers['Origin'].to_s,request.env['frontend.own_origin']))
  end
  def preflight = head(:no_content)
  def get_config = render_data(FrontendObservabilityService.config(true))
  def save_config = render_data(FrontendObservabilityService.save_config(telemetry_body))
  def summary = render_data(FrontendObservabilityService.summary(FrontendObservability.query(request.query_parameters)))
  def events = render_data(FrontendObservabilityService.events(FrontendObservability.query(request.query_parameters)))
  def alerts = render_data(FrontendObservabilityService.history(FrontendObservability.query(request.query_parameters)))
  private
  def telemetry_body
    JSON.parse(request.raw_post)
  rescue JSON::ParserError
    raise ApiException.new('JSON格式无效',400)
  end
end
