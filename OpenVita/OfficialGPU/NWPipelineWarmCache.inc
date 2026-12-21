using Stage=OfficialPipelineRecipe::Stage;
struct OfficialWarmCache {
    using Recipe=OfficialPipelineRecipe::Recipe;
    std::mutex mutex;
    std::map<vk::ShaderModule,Bytes> modules;
    std::set<vk::ShaderModule> stored;
    std::map<vk::RenderPass,std::array<uint32_t,6>> passes;
    std::map<Bytes,vk::Pipeline> ready;
    std::set<Bytes> used;
    Bytes version(VKState &s) {
        Writer w;const std::string engine=NWVITA_GRAPHICS_ENGINE_HASH;w.blob(engine.data(),engine.size());w.u32(shader::CURRENT_VERSION);w.u32(s.get_features_mask());
        const auto properties=s.physical_device.getProperties();w.blob(properties.pipelineCacheUUID.data(),VK_UUID_SIZE);w.u32(properties.vendorID);w.u32(properties.deviceID);w.u32(properties.driverVersion);w.u32(uint32_t(s.deep_stencil_use));return w.data;
    }
    void module(vk::ShaderModule m,const uint32_t *code,size_t bytes) {
        std::lock_guard lock(mutex);auto p=reinterpret_cast<const uint8_t*>(code);modules[m]=Bytes(p,p+bytes);stored.erase(m);
    }
    Recipe capture(const vk::GraphicsPipelineCreateInfo &i,uint32_t vert,uint32_t frag) {
        std::lock_guard lock(mutex);Recipe o;o.pass=passes.at(i.renderPass);o.vert=vert;o.frag=frag;
        for(uint32_t n=0;n<i.stageCount;++n){auto &s=i.pStages[n];Stage t;t.stage=s.stage;t.code=modules.at(s.module);t.entry=s.pName;if(s.pSpecializationInfo){auto &spec=*s.pSpecializationInfo;t.entries.assign(spec.pMapEntries,spec.pMapEntries+spec.mapEntryCount);auto p=static_cast<const uint8_t*>(spec.pData);t.spec.assign(p,p+spec.dataSize);}o.stages.push_back(std::move(t));}
        auto &v=*i.pVertexInputState;o.bindings.assign(v.pVertexBindingDescriptions,v.pVertexBindingDescriptions+v.vertexBindingDescriptionCount);o.attributes.assign(v.pVertexAttributeDescriptions,v.pVertexAttributeDescriptions+v.vertexAttributeDescriptionCount);
        o.assembly=*i.pInputAssemblyState;o.raster=*i.pRasterizationState;o.samples=*i.pMultisampleState;o.depth=*i.pDepthStencilState;
        auto &b=*i.pColorBlendState;o.blendFlags=b.flags;o.logicEnable=b.logicOpEnable;o.logic=b.logicOp;std::copy_n(b.blendConstants.data(),4,o.constants.begin());o.attachments.assign(b.pAttachments,b.pAttachments+b.attachmentCount);
        o.dynamic.assign(i.pDynamicState->pDynamicStates,i.pDynamicState->pDynamicStates+i.pDynamicState->dynamicStateCount);o.viewports=i.pViewportState->viewportCount;o.scissors=i.pViewportState->scissorCount;return o;
    }
    vk::Pipeline create(PipelineCache &cache,VKState &state,Recipe &o,vk::RenderPass pass) {
        std::vector<vk::ShaderModule> modules;std::vector<vk::PipelineShaderStageCreateInfo> stages;std::vector<vk::SpecializationInfo> specs(o.stages.size());
        try {
            for(size_t n=0;n<o.stages.size();++n){auto &s=o.stages[n];std::vector<uint32_t> code(s.code.size()/4);memcpy(code.data(),s.code.data(),s.code.size());vk::ShaderModuleCreateInfo si{};si.codeSize=s.code.size();si.pCode=code.data();auto m=state.device.createShaderModule(si);modules.push_back(m);specs[n].setMapEntries(s.entries);specs[n].dataSize=s.spec.size();specs[n].pData=s.spec.data();vk::PipelineShaderStageCreateInfo stage{};stage.stage=s.stage;stage.module=m;stage.pName=s.entry.c_str();stage.pSpecializationInfo=s.spec.empty()?nullptr:&specs[n];stages.push_back(stage);}
            vk::PipelineVertexInputStateCreateInfo vi{};vi.setVertexBindingDescriptions(o.bindings);vi.setVertexAttributeDescriptions(o.attributes);
            vk::PipelineColorBlendStateCreateInfo blend{};blend.flags=o.blendFlags;blend.logicOpEnable=o.logicEnable;blend.logicOp=o.logic;blend.blendConstants=o.constants;blend.setAttachments(o.attachments);
            vk::PipelineDynamicStateCreateInfo dynamic{};dynamic.setDynamicStates(o.dynamic);vk::PipelineViewportStateCreateInfo viewport{};viewport.viewportCount=o.viewports;viewport.scissorCount=o.scissors;
            vk::GraphicsPipelineCreateInfo pi{};pi.setStages(stages);pi.pVertexInputState=&vi;pi.pInputAssemblyState=&o.assembly;pi.pRasterizationState=&o.raster;pi.pMultisampleState=&o.samples;pi.pDepthStencilState=&o.depth;pi.pColorBlendState=&blend;pi.pDynamicState=&dynamic;pi.pViewportState=&viewport;pi.layout=cache.pipeline_layouts[o.vert][o.frag];pi.renderPass=pass;
            auto pipeline=cache.create_warm_pipeline(pi);for(auto m:modules)state.device.destroyShaderModule(m);return pipeline;
        }catch(...){for(auto m:modules)state.device.destroyShaderModule(m);return nullptr;}
    }
};
